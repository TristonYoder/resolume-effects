// Offscreen render test for LyricFlip (macOS). Loads the built plugin like a host would, renders one
// frame from synthetic inputs and checks pixels. Exits non-zero on any failure.
//
// Usage: lyricflip_render_test <path to LyricFlip.bundle/Contents/MacOS/LyricFlip>
//
// Copyright (C) 2026 Triston Yoder; 7 & Co. - AGPL-3.0-or-later
#ifndef GL_SILENCE_DEPRECATION
#	define GL_SILENCE_DEPRECATION
#endif
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <dlfcn.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <vector>

typedef union { uint32_t UIntValue; void* PointerValue; } FFMixed;
typedef FFMixed ( *PlugMain )( uint32_t, FFMixed, void* );
struct Viewport { GLuint x, y, w, h; };
struct Tex { uint32_t W, H, HW, HH; GLuint Handle; };
struct Proc { uint32_t n; Tex** tex; GLuint hostFBO; };
struct SetParam { uint32_t idx; FFMixed val; };

enum : uint32_t { FF_INITIALISE_V2 = 34, FF_GET_NUM_PARAMETERS = 4, FF_GET_PARAMETER_NAME = 5, FF_SET_PARAMETER = 8,
	FF_PROCESS_OPENGL = 17, FF_INSTANTIATE_GL = 18, FF_DEINSTANTIATE_GL = 19 };
enum { P_OPACITY, P_SOURCE_HEIGHT, P_SOURCE_WIDTH, P_POSITION_Y, P_LYRIC_NUDGE, P_DARKEN, P_BLUR, P_FLIP_H, P_FLIP_V, P_SHOW_LYRIC,
	P_AO_ON, P_AO_MERGE, P_AO_SLOTS };
// Each Advanced Output slot has Match, Size %, Pos Y %.
static uint32_t aoMatch( int slot ) { return P_AO_SLOTS + slot * 3; }
static uint32_t aoSize( int slot ) { return P_AO_SLOTS + slot * 3 + 1; }
static uint32_t aoPosY( int slot ) { return P_AO_SLOTS + slot * 3 + 2; }
static const uint32_t P_AO_FIT = P_AO_SLOTS + 24;

static const int W = 192, H = 108;
static int failures = 0;

// A small Advanced Output setup for the 192x108 test frame. IMAG L1 and L2 touch; "Off" is disabled.
static const char kAdvancedOutput[] = R"(<?xml version="1.0" encoding="utf-8"?>
<ScreenSetup name="ScreenSetup">
	<screens>
		<Screen name="Wall" uniqueId="1">
			<layers>
				<Slice uniqueId="2">
					<Params name="Common">
						<Param name="Name" T="STRING" default="Layer" value="IMAG L1"/>
						<Param name="Enabled" T="BOOL" default="1" value="1"/>
					</Params>
					<InputRect orientation="0"><v x="0" y="0"/><v x="48" y="0"/><v x="48" y="54"/><v x="0" y="54"/></InputRect>
					<OutputRect orientation="0"><v x="0" y="0"/><v x="999" y="0"/><v x="999" y="999"/><v x="0" y="999"/></OutputRect>
				</Slice>
				<Slice uniqueId="3">
					<Params name="Common">
						<Param name="Name" T="STRING" default="Layer" value="IMAG L2"/>
						<Param name="Enabled" T="BOOL" default="1" value="1"/>
					</Params>
					<InputRect orientation="0"><v x="48" y="0"/><v x="64" y="0"/><v x="64" y="54"/><v x="48" y="54"/></InputRect>
				</Slice>
				<Slice uniqueId="4">
					<Params name="Common">
						<Param name="Name" T="STRING" default="Layer" value="Off"/>
						<Param name="Enabled" T="BOOL" default="1" value="0"/>
					</Params>
					<InputRect orientation="0"><v x="0" y="60"/><v x="40" y="60"/><v x="40" y="108"/><v x="0" y="108"/></InputRect>
				</Slice>
			</layers>
		</Screen>
		<Screen name="Side &amp; Stage" uniqueId="5">
			<layers>
				<Slice uniqueId="6">
					<Params name="Common">
						<Param name="Name" T="STRING" default="Layer" value="Center"/>
						<Param name="Enabled" T="BOOL" default="1" value="1"/>
					</Params>
					<InputRect orientation="0"><v x="100" y="60"/><v x="192" y="60"/><v x="192" y="108"/><v x="100" y="108"/></InputRect>
				</Slice>
			</layers>
		</Screen>
		<Screen name="Broadcast" uniqueId="7">
			<layers>
				<Slice uniqueId="8">
					<Params name="Common">
						<Param name="Name" T="STRING" default="Layer" value="Broadcast Center"/>
						<Param name="Enabled" T="BOOL" default="1" value="1"/>
					</Params>
					<InputRect orientation="0"><v x="70" y="60"/><v x="98" y="60"/><v x="98" y="108"/><v x="70" y="108"/></InputRect>
				</Slice>
			</layers>
		</Screen>
	</screens>
</ScreenSetup>
)";

static GLuint makeTex( const std::vector< uint8_t >* px )
{
	GLuint t;
	glGenTextures( 1, &t );
	glBindTexture( GL_TEXTURE_2D, t );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, px ? px->data() : nullptr );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glBindTexture( GL_TEXTURE_2D, 0 );
	return t;
}

int main( int argc, char** argv )
{
	setvbuf( stdout, nullptr, _IONBF, 0 );
	if( argc < 2 ) { printf( "usage: %s <plugin binary>\n", argv[ 0 ] ); return 2; }

	char aoPath[] = "/tmp/lyricflip_ao_XXXXXX";
	int aoFd      = mkstemp( aoPath );
	if( aoFd < 0 || write( aoFd, kAdvancedOutput, sizeof( kAdvancedOutput ) - 1 ) < 0 ) { printf( "can't write %s\n", aoPath ); return 2; }
	close( aoFd );
	setenv( "LYRICFLIP_AO_FILE", aoPath, 1 );

	CGLPixelFormatAttribute attrs[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core, (CGLPixelFormatAttribute)0 };
	CGLPixelFormatObj pf; GLint npf;
	if( CGLChoosePixelFormat( attrs, &pf, &npf ) != kCGLNoError || !pf ) { printf( "no GL pixel format\n" ); return 2; }
	CGLContextObj ctx; CGLCreateContext( pf, nullptr, &ctx ); CGLSetCurrentContext( ctx );
	printf( "GL: %s / %s\n", glGetString( GL_VERSION ), glGetString( GL_RENDERER ) );

	void* lib = dlopen( argv[ 1 ], RTLD_NOW );
	if( !lib ) { printf( "dlopen failed: %s\n", dlerror() ); return 1; }
	PlugMain pm = (PlugMain)dlsym( lib, "plugMain" );
	if( !pm ) { printf( "plugMain not exported\n" ); return 1; }

	FFMixed none{};
	pm( FF_INITIALISE_V2, none, nullptr );
	uint32_t np = pm( FF_GET_NUM_PARAMETERS, none, nullptr ).UIntValue;
	printf( "%u parameters:", np );
	for( uint32_t i = 0; i < np; ++i ) { FFMixed m; m.UIntValue = i; printf( " [%s]", (char*)pm( FF_GET_PARAMETER_NAME, m, nullptr ).PointerValue ); }
	printf( "\n" );

	// Background: left half red, right half green. Textures are bottom-row-first.
	std::vector< uint8_t > dest( W * H * 4 ), src( W * H * 4, 0 );
	for( int y = 0; y < H; ++y )
		for( int x = 0; x < W; ++x )
		{
			uint8_t* p = &dest[ ( y * W + x ) * 4 ];
			p[ 0 ] = x < W / 2 ? 255 : 0; p[ 1 ] = x < W / 2 ? 0 : 255; p[ 2 ] = 0; p[ 3 ] = 255;
		}
	// Source: a white lyric line in the top half (rows 4-9 from top) and a white key box in the bottom half
	// (rows 56-89), transparent elsewhere. H/2 = 54, so the lyric drops to rows 58-63.
	auto white = [ & ]( int rowTop, int x ) { uint8_t* p = &src[ ( ( H - 1 - rowTop ) * W + x ) * 4 ]; p[ 0 ] = p[ 1 ] = p[ 2 ] = p[ 3 ] = 255; };
	for( int r = 4; r < 10; ++r ) for( int x = 60; x < 130; ++x ) white( r, x );
	for( int r = 56; r < 90; ++r ) for( int x = 10; x < 182; ++x ) white( r, x );

	GLuint tDest = makeTex( &dest ), tSrc = makeTex( &src ), tOut = makeTex( nullptr ), fbo;
	glGenFramebuffers( 1, &fbo );
	glBindFramebuffer( GL_FRAMEBUFFER, fbo );
	glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tOut, 0 );
	glViewport( 0, 0, W, H );

	Viewport vp{ 0, 0, W, H }; FFMixed m; m.PointerValue = &vp;
	void* inst = pm( FF_INSTANTIATE_GL, m, nullptr ).PointerValue;
	if( !inst || (uintptr_t)inst == 0xFFFFFFFF ) { printf( "FAIL: plugin did not instantiate (shader compile?)\n" ); return 1; }

	auto setf = [ & ]( uint32_t i, float v ) { SetParam sp{ i, {} }; memcpy( &sp.val.UIntValue, &v, 4 ); FFMixed a; a.PointerValue = &sp; pm( FF_SET_PARAMETER, a, inst ); };
	auto render = [ & ]() {
		Tex a{ W, H, W, H, tDest }, b{ W, H, W, H, tSrc }; Tex* ts[] = { &a, &b };
		Proc pr{ 2, ts, fbo }; FFMixed p; p.PointerValue = &pr;
		uint32_t r = pm( FF_PROCESS_OPENGL, p, inst ).UIntValue;
		GLenum e = glGetError();
		if( r != 0 || e != GL_NO_ERROR ) { printf( "FAIL: process returned %u, GL error 0x%x\n", r, e ); ++failures; }
		std::vector< uint8_t > o( W * H * 4 );
		glReadPixels( 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, o.data() );
		return o;
	};
	auto expect = [ & ]( const std::vector< uint8_t >& o, const char* what, int rowTop, int x, int r, int g, int b ) {
		const uint8_t* p = &o[ ( ( H - 1 - rowTop ) * W + x ) * 4 ];
		bool ok = abs( p[ 0 ] - r ) <= 2 && abs( p[ 1 ] - g ) <= 2 && abs( p[ 2 ] - b ) <= 2;
		printf( "%s %-34s got %3d %3d %3d  want %3d %3d %3d\n", ok ? "ok  " : "FAIL", what, p[ 0 ], p[ 1 ], p[ 2 ], r, g, b );
		if( !ok ) ++failures;
	};

	setf( P_DARKEN, 0.25f );
	// The checks below use source-row geometry, so cancel the automatic centring (half of the key band).
	setf( P_POSITION_Y, -27.f );  // full frame: key band is 54 px

	for( float blurPx : { 0.f, 20.f } )
	{
		printf( "-- blur %.0f px\n", blurPx );
		setf( P_BLUR, blurPx );
		auto o = render();
		expect( o, "top half passes through (red)", 30, 20, 255, 0, 0 );
		expect( o, "top half passes through (green)", 30, 170, 0, 255, 0 );
		expect( o, "original lyric spot is untouched", 6, 70, 255, 0, 0 );
		expect( o, "box left shows flipped, darkened", 57, 20, 0, 191, 0 );
		expect( o, "box right shows flipped, darkened", 75, 170, 191, 0, 0 );
		expect( o, "lyric dropped by half height", 60, 90, 255, 255, 255 );
		expect( o, "box beside lyric still flipped", 60, 30, 0, 191, 0 );
		expect( o, "below box passes through", 100, 20, 255, 0, 0 );
	}

	printf( "-- lyric nudge +10 px\n" );
	setf( P_BLUR, 0.f ); setf( P_LYRIC_NUDGE, 10.f );  // lyric rows 4-9 -> 68-73
	{
		auto n = render();
		expect( n, "nudged lyric lands lower", 70, 90, 255, 255, 255 );
		expect( n, "old lyric spot now flipped", 60, 90, 0, 191, 0 );
	}
	setf( P_LYRIC_NUDGE, 0.f );

	printf( "-- lyric off, flip off\n" );
	setf( P_BLUR, 0.f ); setf( P_SHOW_LYRIC, 0.f ); setf( P_FLIP_H, 0.f );
	auto o = render();
	expect( o, "lyric hidden", 60, 90, 191, 0, 0 );
	expect( o, "no flip: box left darkened red", 57, 20, 191, 0, 0 );

	printf( "-- short source strip (Source Height 40) centred in the frame\n" );
	// Strip occupies rows 34-73 (mid 54, half 20): lyric rows 36-39, key box rows 56-69.
	std::fill( src.begin(), src.end(), 0 );
	for( int r = 36; r < 40; ++r ) for( int x = 60; x < 130; ++x ) white( r, x );
	for( int r = 56; r < 70; ++r ) for( int x = 10; x < 182; ++x ) white( r, x );
	glDeleteTextures( 1, &tSrc );
	tSrc = makeTex( &src );
	setf( P_SHOW_LYRIC, 1.f ); setf( P_SOURCE_HEIGHT, 40.f );

	printf( "-- Position Y 0: key band centred on the frame\n" );
	setf( P_POSITION_Y, 0.f );  // band 54-73 -> 44-63 (centred on row 54); box 56-69 -> 46-59
	o = render();
	expect( o, "centred: lyric in band", 47, 90, 255, 255, 255 );
	expect( o, "centred: key at frame centre", 54, 20, 191, 0, 0 );
	expect( o, "centred: below band passes", 66, 20, 255, 0, 0 );

	setf( P_POSITION_Y, -10.f );  // cancel centring (band 20 px) for the source-row checks
	o = render();
	expect( o, "strip: lyric dropped by 20 px", 57, 90, 255, 255, 255 );
	expect( o, "strip: key beside lyric darkened", 57, 20, 191, 0, 0 );
	expect( o, "strip: original lyric spot untouched", 37, 90, 255, 0, 0 );
	expect( o, "strip: below key passes through", 80, 20, 255, 0, 0 );
	printf( "-- Position Y +10 px (up)\n" );
	setf( P_POSITION_Y, 0.f );  // +10 from the cancelled baseline; key rows 56-69 -> 46-59, lyric 56-59 -> 46-49
	o = render();
	expect( o, "moved: lyric 10 px higher", 47, 90, 255, 255, 255 );
	expect( o, "moved: key 10 px higher", 50, 20, 191, 0, 0 );
	expect( o, "moved: old key bottom now passes", 65, 20, 255, 0, 0 );
	setf( P_POSITION_Y, -20.f );  // -10 from baseline; key -> rows 66-79, lyric -> 66-69
	o = render();
	expect( o, "moved down: lyric 10 px lower", 67, 90, 255, 255, 255 );
	expect( o, "moved down: key reaches row 78", 78, 20, 191, 0, 0 );
	expect( o, "moved down: old key top passes", 57, 20, 255, 0, 0 );

	setf( P_POSITION_Y, 0.f );  // single window centred: key rows 46-59, lyric rows 46-49

	printf( "-- Advanced Output slices (flip on)\n" );
	auto sett = [ & ]( uint32_t i, const char* v ) { SetParam sp{ i, {} }; sp.val.PointerValue = (void*)v; FFMixed a; a.PointerValue = &sp; pm( FF_SET_PARAMETER, a, inst ); };
	setf( P_FLIP_H, 1.f );
	setf( P_AO_ON, 1.f ); sett( aoMatch( 0 ), "IMAG L1, IMAG L2" );
	// IMAG L1 + L2 merge into (0,0)-(64,54): scale 64/192, window centred at (32, 27).
	o = render();
	expect( o, "AO merged: lyric in region", 25, 30, 255, 255, 255 );
	expect( o, "AO merged: key mirrored in region", 28, 10, 191, 0, 0 );
	expect( o, "AO merged: key right edge", 26, 55, 191, 0, 0 );
	expect( o, "AO: single window not drawn", 47, 90, 255, 0, 0 );
	expect( o, "AO: outside region passes", 28, 70, 255, 0, 0 );
	expect( o, "AO: below window passes", 40, 10, 255, 0, 0 );

	setf( P_AO_MERGE, 0.f );  // IMAG L2 alone: (48,0)-(64,54), scale 16/192, centred at (56, 27)
	o = render();
	expect( o, "AO unmerged: L2 has its own lyric", 26, 55, 255, 255, 255 );
	setf( P_AO_MERGE, 1.f );

	setf( aoPosY( 0 ), 100.f );  // flush with the region's top: window centre y 3.33
	o = render();
	expect( o, "AO Pos Y 100: lyric at top", 1, 30, 255, 255, 255 );
	expect( o, "AO Pos Y 100: old spot passes", 25, 30, 255, 0, 0 );
	setf( aoPosY( 0 ), 0.f );

	setf( aoSize( 0 ), 50.f );  // half size: scale 1/6, key rows 25.7-28, x 18-46
	o = render();
	expect( o, "AO size 50%: key still centred", 27, 20, 191, 0, 0 );
	expect( o, "AO size 50%: key is narrower", 27, 5, 255, 0, 0 );
	expect( o, "AO size 50%: key is shorter", 28, 10, 255, 0, 0 );
	setf( aoSize( 0 ), 100.f );

	sett( aoMatch( 0 ), "Center" );  // (100,60)-(192,108), scale 92/192, centre (146, 84)
	o = render();
	expect( o, "AO name: Center lyric", 81, 146, 255, 255, 255 );
	expect( o, "AO name: IMAG not drawn", 25, 30, 255, 0, 0 );
	expect( o, "AO name: not Broadcast Center", 83, 84, 255, 0, 0 );

	sett( aoMatch( 0 ), "imag l1, IMAG L2, center" );  // several names, any case
	o = render();
	expect( o, "AO name list: IMAG", 25, 30, 255, 255, 255 );
	expect( o, "AO name list: Center", 81, 146, 255, 255, 255 );

	sett( aoMatch( 0 ), "\"Broadcast Center\"" );  // quotes are ignored; (70,60)-(98,108), scale 28/192
	o = render();
	expect( o, "AO quoted name: Broadcast Center", 83, 84, 191, 0, 0 );
	expect( o, "AO quoted name: not Center", 81, 146, 0, 255, 0 );

	sett( aoMatch( 0 ), "imag" );  // partial names match nothing
	o = render();
	expect( o, "AO partial name misses", 25, 30, 255, 0, 0 );
	sett( aoMatch( 0 ), "Wall" );  // nor do screen names
	o = render();
	expect( o, "AO screen name misses", 25, 30, 255, 0, 0 );

	sett( aoMatch( 0 ), "*" );
	o = render();
	expect( o, "AO *: IMAG", 25, 30, 255, 255, 255 );
	expect( o, "AO *: Center", 81, 146, 255, 255, 255 );

	sett( aoMatch( 0 ), "" );
	o = render();
	expect( o, "AO empty match: nothing", 25, 30, 255, 0, 0 );

	printf( "-- Advanced Output slots, each with its own settings\n" );
	// Slot 1: IMAG at 100%, centred. Slot 2: Center pushed to the top of its region (window centre y 64.8).
	sett( aoMatch( 0 ), "IMAG L1, IMAG L2" );
	sett( aoMatch( 1 ), "Center" ); setf( aoPosY( 1 ), 100.f );
	o = render();
	expect( o, "slot 1: IMAG centred", 25, 30, 255, 255, 255 );
	expect( o, "slot 2: Center at top", 61, 146, 255, 255, 255 );
	expect( o, "slot 2: old centre spot passes", 81, 146, 0, 255, 0 );
	setf( aoSize( 0 ), 50.f );
	o = render();
	expect( o, "slot 1 size doesn't touch slot 2", 61, 146, 255, 255, 255 );
	expect( o, "slot 1 smaller", 28, 10, 255, 0, 0 );
	setf( aoSize( 0 ), 100.f ); sett( aoMatch( 1 ), "" ); setf( aoPosY( 1 ), 0.f );

	printf( "-- AO Fit with Source Width 48 (Center: (100,60)-(192,108), centre (146, 84))\n" );
	sett( aoMatch( 0 ), "Center" ); setf( P_SOURCE_WIDTH, 48.f );
	o = render();  // Pixel Perfect: 1:1, lyric rows 76-80, key rows 76-90
	expect( o, "Pixel Perfect: lyric 1:1", 77, 146, 255, 255, 255 );
	expect( o, "Pixel Perfect: below key passes", 93, 146, 0, 255, 0 );
	setf( P_AO_FIT, 1.f );  // Max Width: 92/48 = 1.92x, key rows 68.6-95.5
	o = render();
	expect( o, "Max Width: key scaled up", 93, 146, 0, 191, 0 );
	setf( P_SOURCE_WIDTH, 184.f ); setf( P_AO_FIT, 0.f );  // wider than the region: Pixel Perfect shrinks to 0.5x
	o = render();  // lyric rows 80-82, key rows 80-87
	expect( o, "Pixel Perfect shrinks: lyric", 80, 146, 255, 255, 255 );
	expect( o, "Pixel Perfect shrinks: 1:1 spot passes", 77, 146, 0, 255, 0 );
	setf( P_SOURCE_WIDTH, 0.f );

	sett( aoMatch( 0 ), "Off" );  // a disabled slice is used too: (0,60)-(40,108), scale 40/192, centre (20, 84)
	o = render();
	expect( o, "AO disabled slice is drawn", 83, 20, 191, 0, 0 );

	setf( P_AO_ON, 0.f ); sett( aoMatch( 0 ), "" ); setf( P_FLIP_H, 0.f );
	o = render();
	expect( o, "AO off: single window back", 47, 90, 255, 255, 255 );
	setf( P_POSITION_Y, -27.f );

	setf( P_SOURCE_HEIGHT, 0.f );  // full frame: drop would be 54 px, out of the key
	o = render();
	expect( o, "full-frame mode: no lyric at strip spot", 57, 90, 191, 0, 0 );

	printf( "-- opacity 0\n" );
	setf( P_OPACITY, 0.f );
	o = render();
	expect( o, "opacity 0 shows plain background", 57, 20, 255, 0, 0 );

	pm( FF_DEINSTANTIATE_GL, none, inst );
	unlink( aoPath );
	printf( failures ? "\n%d check(s) FAILED\n" : "\nall checks passed\n", failures );
	return failures ? 1 : 0;
}
