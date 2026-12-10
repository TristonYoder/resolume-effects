// Lyric Flip - an FFGL blend mode (mixer) for Resolume Arena / Avenue.
// Copyright (C) 2026 Triston Yoder; 7 & Co.
//
// This program is free software: you can redistribute it and/or modify it under the terms of the
// GNU Affero General Public License as published by the Free Software Foundation, either version 3
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
// even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
// Affero General Public License for more details. You should have received a copy of the GNU Affero
// General Public License along with this program. If not, see <https://www.gnu.org/licenses/>.
//
// Put it on a layer that plays a lyric source (NDI, etc.). Whatever the source, it is split in half:
//   * the top 50% holds the lyric, and
//   * the bottom 50% holds the background key (any opaque shape).
// The key's alpha marks a window: inside it, the content underneath the layer is shown mirrored,
// darkened and blurred. The top half is moved down by half the source height (plus "Lyric Nudge"), so it
// lands on the same spot in the bottom half, and is drawn on top of the window. The top half itself is
// never drawn in place; outside the key the content underneath passes through untouched.
//
// The blend sees the layer's frame, not the raw source. When the source is shorter than that frame (e.g. a
// 2592x246 strip fitted into a 2592x1536 layer), set "Source Height" to the strip's height as it appears
// in the frame. The strip is assumed to be centred vertically, so the split is always the frame's midline.
// 0 means the source fills the frame.
//
// The result (key window with the lyric in it) is centred on the frame at "Position Y" 0; Position Y
// moves it up (+) or down (-). Leave the clip
// itself centred: the blend can't see the clip's Transform, so moving the clip would not move the split.
//
// Pixel values (Source Height, Position Y, Lyric Nudge, Blur) are measured on the layer's frame.

#include <FFGLSDK.h>
#include <memory>
#include <string>

using namespace ffglex;
using namespace ffglqs;

#ifndef FFGL_PLUGIN_VERSION_MAJOR
#	define FFGL_PLUGIN_VERSION_MAJOR 1
#	define FFGL_PLUGIN_VERSION_MINOR 0
#endif

class LyricFlip : public Plugin
{
public:
	LyricFlip();

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	const char* GetShortName() override
	{
		static const char* sname = "LFlp";
		return sname;
	}

private:
	// Named so they can't collide with members of ffglqs::Plugin (which has its own shader strings).
	FFGLShader lfShader;
	FFGLScreenQuad lfQuad;

	std::shared_ptr< Param > opacity;
	std::shared_ptr< ParamRange > sourceHeight, positionY, lyricNudge, darken, blur;
	std::shared_ptr< ParamBool > flipH, flipV, showLyric;
};

static CFFGLPluginInfo PluginInfo(
	PluginFactory< LyricFlip >,
	"TYLF",            // Unique plugin ID
	"Lyric Flip",      // Name shown in the blend mode list
	2, 1,              // FFGL API version
	FFGL_PLUGIN_VERSION_MAJOR, FFGL_PLUGIN_VERSION_MINOR,
	FF_MIXER,
	"Top half of the source is the lyric, bottom half the key: mirrors, darkens and blurs what's behind the key, and drops the lyric onto it.",
	"Triston Yoder; 7 & Co. - AGPL-3.0" );

static const char kVertexShader[] = R"(#version 410 core
layout( location = 0 ) in vec4 vPosition;
layout( location = 1 ) in vec2 vUV;

out vec2 screenUV;

void main()
{
	gl_Position = vPosition;
	screenUV = vUV;
}
)";

static const char kFragmentShader[] = R"(#version 410 core
uniform sampler2D textureDest;  // everything underneath this layer
uniform sampler2D textureSrc;   // this layer: the lyric NDI
uniform vec2 maxUVDest;
uniform vec2 maxUVSrc;

uniform float uOpacity;
uniform float uSourceHeight;
uniform float uPositionY;
uniform float uLyricNudge;
uniform float uDarken;
uniform float uBlur;
uniform bool uFlipH;
uniform bool uFlipV;
uniform bool uShowLyric;

in vec2 screenUV;
out vec4 fragColor;

vec4 dest( vec2 uv ) { return texture( textureDest, clamp( uv, vec2( 0.0 ), vec2( 1.0 ) ) * maxUVDest ); }
vec4 src( vec2 uv )
{
	if( uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 )
		return vec4( 0.0 );
	return texture( textureSrc, uv * maxUVSrc );
}

void main()
{
	vec2 srcSize  = vec2( textureSize( textureSrc, 0 ) ) * maxUVSrc;
	vec2 destSize = vec2( textureSize( textureDest, 0 ) ) * maxUVDest;

	vec4 background = dest( screenUV );

	// The source (centred in the frame) is split in half at the frame's midline: lyric on top, key below.
	float srcH      = uSourceHeight >= 1.0 ? min( uSourceHeight, srcSize.y ) : srcSize.y;
	float halfH     = 0.5 * srcH;
	float mid       = 0.5 * srcSize.y;
	// Row in the source (from the top) that lands on this pixel. The key band (source rows mid..mid+halfH) is
	// shifted up by halfH/2 so it is centred on the frame at Position Y 0; Position Y moves it up (+).
	float pxFromTop = ( 1.0 - screenUV.y ) * srcSize.y + 0.5 * halfH + uPositionY;

	// Key: the source's alpha, bottom half of the source only.
	vec2 keyUV = vec2( screenUV.x, 1.0 - pxFromTop / srcSize.y );
	float key  = ( pxFromTop >= mid && pxFromTop < mid + halfH ) ? src( keyUV ).a : 0.0;

	// Mirrored, blurred, darkened background.
	vec2 fuv = screenUV;
	if( uFlipH ) fuv.x = 1.0 - fuv.x;
	if( uFlipV ) fuv.y = 1.0 - fuv.y;

	vec4 flipped;
	if( uBlur < 0.5 )
	{
		flipped = dest( fuv );
	}
	else
	{
		// 9x9 gaussian, taps spread across the blur radius.
		vec2 stepUV  = ( uBlur / 4.0 ) / destSize;
		float sigma  = 2.0;
		vec4 sum     = vec4( 0.0 );
		float wsum   = 0.0;
		for( int y = -4; y <= 4; ++y )
		{
			for( int x = -4; x <= 4; ++x )
			{
				float w = exp( -float( x * x + y * y ) / ( 2.0 * sigma * sigma ) );
				sum += dest( fuv + vec2( x, y ) * stepUV ) * w;
				wsum += w;
			}
		}
		flipped = sum / wsum;
	}
	flipped.rgb *= ( 1.0 - uDarken );

	vec4 result = mix( background, flipped, key );

	// Top half (the lyric), moved down onto the bottom half. Only take pixels from the top half.
	if( uShowLyric )
	{
		float lyricPx = pxFromTop - halfH - uLyricNudge;
		if( lyricPx >= mid - halfH && lyricPx < mid )
		{
			vec2 luv   = vec2( screenUV.x, 1.0 - lyricPx / srcSize.y );
			vec4 lyric = src( luv );  // premultiplied
			result     = lyric + result * ( 1.0 - lyric.a );
		}
	}

	fragColor = mix( background, result, uOpacity );
}
)";

LyricFlip::LyricFlip()
{
	SetMinInputs( 2 );
	SetMaxInputs( 2 );

	// Resolume drives the first mixer parameter ("Opacity") as the blend amount.
	AddParam( opacity = Param::Create( "Opacity", 1.0f ) );
	AddParam( sourceHeight = ParamRange::Create( "Source Height", 0.0f, { 0.0f, 4320.0f } ) );
	// Fine-tune on top of the automatic half-height drop. New name, so old "Lyric Offset" values don't carry over.
	AddParam( positionY = ParamRange::Create( "Position Y", 0.0f, { -4320.0f, 4320.0f } ) );
	AddParam( lyricNudge = ParamRange::Create( "Lyric Nudge", 0.0f, { -1080.0f, 1080.0f } ) );
	AddParam( darken = ParamRange::Create( "Darken", 0.25f, { 0.0f, 1.0f } ) );
	AddParam( blur = ParamRange::Create( "Blur", 40.0f, { 0.0f, 200.0f } ) );
	AddParam( flipH = ParamBool::Create( "Flip Horizontal", true ) );
	AddParam( flipV = ParamBool::Create( "Flip Vertical", false ) );
	AddParam( showLyric = ParamBool::Create( "Show Lyric", true ) );
}

FFResult LyricFlip::InitGL( const FFGLViewportStruct* vp )
{
	if( !lfShader.Compile( kVertexShader, kFragmentShader ) )
	{
		DeInitGL();
		return FF_FAIL;
	}
	if( !lfQuad.Initialise() )
	{
		DeInitGL();
		return FF_FAIL;
	}
	return CFFGLPlugin::InitGL( vp );
}

FFResult LyricFlip::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	if( pGL->numInputTextures < 2 || pGL->inputTextures[ 0 ] == nullptr || pGL->inputTextures[ 1 ] == nullptr )
		return FF_FAIL;

	ScopedShaderBinding shaderBinding( lfShader.GetGLID() );
	ScopedSamplerActivation activateSampler0( 0 );
	Scoped2DTextureBinding textureBinding0( pGL->inputTextures[ 0 ]->Handle );
	ScopedSamplerActivation activateSampler1( 1 );
	Scoped2DTextureBinding textureBinding1( pGL->inputTextures[ 1 ]->Handle );

	lfShader.Set( "textureDest", 0 );
	lfShader.Set( "textureSrc", 1 );

	FFGLTexCoords maxCoords = GetMaxGLTexCoords( *pGL->inputTextures[ 0 ] );
	lfShader.Set( "maxUVDest", maxCoords.s, maxCoords.t );
	maxCoords = GetMaxGLTexCoords( *pGL->inputTextures[ 1 ] );
	lfShader.Set( "maxUVSrc", maxCoords.s, maxCoords.t );

	// Display names have spaces, so uniforms are set explicitly instead of via SendParams().
	lfShader.Set( "uOpacity", opacity->GetValue() );
	lfShader.Set( "uSourceHeight", sourceHeight->GetValue() );
	lfShader.Set( "uPositionY", positionY->GetValue() );
	lfShader.Set( "uLyricNudge", lyricNudge->GetValue() );
	lfShader.Set( "uDarken", darken->GetValue() );
	lfShader.Set( "uBlur", blur->GetValue() );
	lfShader.Set( "uFlipH", flipH->GetValue() > 0.5f );
	lfShader.Set( "uFlipV", flipV->GetValue() > 0.5f );
	lfShader.Set( "uShowLyric", showLyric->GetValue() > 0.5f );

	lfQuad.Draw();
	return FF_SUCCESS;
}

FFResult LyricFlip::DeInitGL()
{
	lfShader.FreeGLResources();
	lfQuad.Release();
	return FF_SUCCESS;
}
