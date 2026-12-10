// Offscreen render test for LyricFlip (macOS). Loads the built plugin like a host would, renders one
// frame from synthetic inputs and checks pixels. Exits non-zero on any failure.
//
// Usage: lyricflip_render_test <path to LyricFlip.bundle/Contents/MacOS/LyricFlip>
//
// Copyright (C) 2026 Triston Yoder; 7 & Co. - AGPL-3.0-or-later
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <dlfcn.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

typedef union { uint32_t UIntValue; void* PointerValue; } FFMixed;
typedef FFMixed ( *PlugMain )( uint32_t, FFMixed, void* );
struct Viewport { GLuint x, y, w, h; };
struct Tex { uint32_t W, H, HW, HH; GLuint Handle; };
struct Proc { uint32_t n; Tex** tex; GLuint hostFBO; };
struct SetParam { uint32_t idx; FFMixed val; };

enum : uint32_t { FF_INITIALISE_V2 = 34, FF_GET_NUM_PARAMETERS = 4, FF_GET_PARAMETER_NAME = 5, FF_SET_PARAMETER = 8,
	FF_PROCESS_OPENGL = 17, FF_INSTANTIATE_GL = 18, FF_DEINSTANTIATE_GL = 19 };
enum { P_OPACITY, P_SOURCE_HEIGHT, P_POSITION_Y, P_LYRIC_NUDGE, P_DARKEN, P_BLUR, P_FLIP_H, P_FLIP_V, P_SHOW_LYRIC };

static const int W = 192, H = 108;
static int failures = 0;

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
	setf( P_POSITION_Y, -27.f );

	setf( P_SOURCE_HEIGHT, 0.f );  // full frame: drop would be 54 px, out of the key
	o = render();
	expect( o, "full-frame mode: no lyric at strip spot", 57, 90, 191, 0, 0 );

	printf( "-- opacity 0\n" );
	setf( P_OPACITY, 0.f );
	o = render();
	expect( o, "opacity 0 shows plain background", 57, 20, 255, 0, 0 );

	pm( FF_DEINSTANTIATE_GL, none, inst );
	printf( failures ? "\n%d check(s) FAILED\n" : "\nall checks passed\n", failures );
	return failures ? 1 : 0;
}
