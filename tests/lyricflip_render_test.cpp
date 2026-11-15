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
enum { P_OPACITY, P_SPLIT, P_LYRIC_OFFSET, P_DARKEN, P_BLUR, P_FLIP_H, P_FLIP_V, P_SHOW_LYRIC };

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
	// NDI: a white lyric line (rows 4-9 from top) and a white box (rows 27-38), transparent elsewhere.
	auto white = [ & ]( int rowTop, int x ) { uint8_t* p = &src[ ( ( H - 1 - rowTop ) * W + x ) * 4 ]; p[ 0 ] = p[ 1 ] = p[ 2 ] = p[ 3 ] = 255; };
	for( int r = 4; r < 10; ++r ) for( int x = 60; x < 130; ++x ) white( r, x );
	for( int r = 27; r < 39; ++r ) for( int x = 10; x < 182; ++x ) white( r, x );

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

	setf( P_SPLIT, 18.f );
	setf( P_LYRIC_OFFSET, 27.f );  // lyric rows 4-9 -> 31-36, inside the box
	setf( P_DARKEN, 0.25f );

	for( float blurPx : { 0.f, 20.f } )
	{
		printf( "-- blur %.0f px\n", blurPx );
		setf( P_BLUR, blurPx );
		auto o = render();
		expect( o, "outside key passes through (red)", 60, 20, 255, 0, 0 );
		expect( o, "outside key passes through (green)", 60, 170, 0, 255, 0 );
		expect( o, "original lyric spot is untouched", 6, 70, 255, 0, 0 );
		expect( o, "box left shows flipped, darkened", 28, 20, 0, 191, 0 );
		expect( o, "box right shows flipped, darkened", 28, 170, 191, 0, 0 );
		expect( o, "lyric moved into box", 33, 90, 255, 255, 255 );
		expect( o, "box beside lyric still flipped", 33, 30, 0, 191, 0 );
		expect( o, "below box passes through", 45, 20, 255, 0, 0 );
	}

	printf( "-- lyric off, flip off\n" );
	setf( P_BLUR, 0.f ); setf( P_SHOW_LYRIC, 0.f ); setf( P_FLIP_H, 0.f );
	auto o = render();
	expect( o, "lyric hidden", 33, 90, 191, 0, 0 );
	expect( o, "no flip: box left darkened red", 28, 20, 191, 0, 0 );

	printf( "-- opacity 0\n" );
	setf( P_OPACITY, 0.f );
	o = render();
	expect( o, "opacity 0 shows plain background", 28, 20, 255, 0, 0 );

	pm( FF_DEINSTANTIATE_GL, none, inst );
	printf( failures ? "\n%d check(s) FAILED\n" : "\nall checks passed\n", failures );
	return failures ? 1 : 0;
}
