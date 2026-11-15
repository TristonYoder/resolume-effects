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
// Put it on a layer that plays a lyric NDI source. The NDI frame is expected to hold:
//   * a lyric line near the top (above "Split"), and
//   * a solid box lower down (below "Split").
// The box's alpha is used as a key: inside it, the content underneath the layer is shown mirrored,
// darkened and blurred. The lyric line is moved down by "Lyric Offset" and drawn on top of that.
// Outside the box the content underneath passes through untouched.
//
// Pixel values (Split, Lyric Offset, Blur) are measured on the NDI frame, top-down, in its own pixels.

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
	std::shared_ptr< ParamRange > split, lyricOffset, darken, blur;
	std::shared_ptr< ParamBool > flipH, flipV, showLyric;
};

static CFFGLPluginInfo PluginInfo(
	PluginFactory< LyricFlip >,
	"TYLF",            // Unique plugin ID
	"Lyric Flip",      // Name shown in the blend mode list
	2, 1,              // FFGL API version
	FFGL_PLUGIN_VERSION_MAJOR, FFGL_PLUGIN_VERSION_MINOR,
	FF_MIXER,
	"Uses a lyric NDI's box as a key: mirrors, darkens and blurs what's behind it, and drops the lyric line into the box.",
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
uniform float uSplit;
uniform float uLyricOffset;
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

	// Key: the NDI's alpha, only below the split line (the box).
	float pxFromTop = ( 1.0 - screenUV.y ) * srcSize.y;
	float key = pxFromTop >= uSplit ? src( screenUV ).a : 0.0;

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

	// Lyric line, moved down into the box. Only take pixels from above the split.
	if( uShowLyric )
	{
		float lyricPx = pxFromTop - uLyricOffset;
		if( lyricPx >= 0.0 && lyricPx < uSplit )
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
	AddParam( split = ParamRange::Create( "Split", 180.0f, { 0.0f, 2160.0f } ) );
	AddParam( lyricOffset = ParamRange::Create( "Lyric Offset", 271.0f, { -2160.0f, 2160.0f } ) );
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
	lfShader.Set( "uSplit", split->GetValue() );
	lfShader.Set( "uLyricOffset", lyricOffset->GetValue() );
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
