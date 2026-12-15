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
// Advanced Output slices: with "Use AO Slices" on, the single window (Position Y) is replaced by windows in the slices of the active
// Advanced Output preset (read from disk, see AdvancedOutput.h). Eight slots ("AO 1".."AO 8") each pick slices
// by name ("Match") and have their own "Size %" and "Pos Y %". "Merge Touching" joins a slot's touching slices
// into one region; in each region the window is scaled ("AO Fit": 1:1 "Pixel Perfect", shrunk only if it doesn't
// fit, or "Max Width", filling the region's width), sized, positioned and clipped to the region. "Source Width"
// is the source's width in the frame (0 = the frame's width), so the fit knows how wide the lyric really is. The background is mirrored within
// the region. At most kMaxSlices regions are drawn.
//
// Pixel values (Source Height, Position Y, Lyric Nudge, Blur) are measured on the layer's frame. Lyric Nudge is
// in source px, so it scales with each slice.

#include <FFGLSDK.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>
#include "AdvancedOutput.h"

using namespace ffglex;
using namespace ffglqs;

#ifndef FFGL_PLUGIN_VERSION_MAJOR
#	define FFGL_PLUGIN_VERSION_MAJOR 2
#	define FFGL_PLUGIN_VERSION_MINOR 1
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
	std::shared_ptr< ParamBool > aoOn, aoMerge;
	struct AoSlot
	{
		std::shared_ptr< ParamText > match;
		std::shared_ptr< ParamRange > size, posY;
	};
	AoSlot aoSlots[ 8 ];
	std::shared_ptr< ParamOption > aoFit;
	std::shared_ptr< ParamRange > sourceWidth;

	lyricflip::AdvancedOutputWatcher aoWatcher;
};

static const int kMaxSlices = 64;  // keep in step with MAX_SLICES in the shader

static CFFGLPluginInfo PluginInfo(
	PluginFactory< LyricFlip >,
	"TYLF",            // Unique plugin ID
	"Lyric Flip",      // Name shown in the blend mode list
	2, 1,              // FFGL API version
	FFGL_PLUGIN_VERSION_MAJOR, FFGL_PLUGIN_VERSION_MINOR,
	FF_MIXER,
	"Top half of the source is the lyric, bottom half the key: mirrors, darkens and blurs what's behind the key, and drops the lyric onto it. Can draw into Advanced Output slices.",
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
#define MAX_SLICES 64
// Per slice, in source-frame px (y from the top):
uniform int uSliceCount;
uniform vec4 uSliceXf[ MAX_SLICES ];    // window centre x, centre y, scale, unused
uniform vec4 uSliceClip[ MAX_SLICES ];  // region x0, y0, x1, y1: drawing is clipped to it and mirrored within it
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
	float srcH  = uSourceHeight >= 1.0 ? min( uSourceHeight, srcSize.y ) : srcSize.y;
	float halfH = 0.5 * srcH;
	float mid   = 0.5 * srcSize.y;
	vec2 screenPx = vec2( screenUV.x * srcSize.x, ( 1.0 - screenUV.y ) * srcSize.y );  // y from the top

	// Slices in order, so later ones draw over earlier ones. For each, the source pixel that lands on this pixel:
	// the window (key band, source rows mid..mid+halfH) is scaled by the slice's scale about its centre and
	// centred on the slice's centre.
	vec4 result = background;
	for( int i = 0; i < uSliceCount; ++i )
	{
		vec4 clip = uSliceClip[ i ];
		if( screenPx.x < clip.x || screenPx.x >= clip.z || screenPx.y < clip.y || screenPx.y >= clip.w )
			continue;
		vec4 xf = uSliceXf[ i ];
		vec2 p  = vec2( ( screenPx.x - xf.x ) / xf.z + 0.5 * srcSize.x, ( screenPx.y - xf.y ) / xf.z + mid + 0.5 * halfH );

		float key = ( p.y >= mid && p.y < mid + halfH ) ? src( vec2( p.x / srcSize.x, 1.0 - p.y / srcSize.y ) ).a : 0.0;
		if( key > 0.0 )
		{
			// Mirrored (within the slice's region), blurred, darkened background.
			vec2 fpx = screenPx;
			if( uFlipH ) fpx.x = clip.x + clip.z - fpx.x;
			if( uFlipV ) fpx.y = clip.y + clip.w - fpx.y;
			vec2 fuv = vec2( fpx.x / srcSize.x, 1.0 - fpx.y / srcSize.y );

			vec4 flipped;
			if( uBlur < 0.5 )
			{
				flipped = dest( fuv );
			}
			else
			{
				// 9x9 gaussian, taps spread across the blur radius.
				vec2 stepUV = ( uBlur / 4.0 ) / destSize;
				float sigma = 2.0;
				vec4 sum    = vec4( 0.0 );
				float wsum  = 0.0;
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
			result = mix( result, flipped, key );
		}

		// Top half (the lyric), moved down onto the bottom half. Only take pixels from the top half.
		if( uShowLyric )
		{
			vec2 lp = vec2( p.x, p.y - halfH - uLyricNudge );
			if( lp.y >= mid - halfH && lp.y < mid )
			{
				vec4 lyric = src( vec2( lp.x / srcSize.x, 1.0 - lp.y / srcSize.y ) );  // premultiplied
				result     = lyric + result * ( 1.0 - lyric.a );
			}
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
	// Width (px) of the source as it sits in the layer's frame, like Source Height; 0 = the frame's width.
	AddParam( sourceWidth = ParamRange::Create( "Source Width", 0.0f, { 0.0f, 16384.0f } ) );
	// Position of the single window (when Advanced Output slices are off).
	AddParam( positionY = ParamRange::Create( "Position Y", 0.0f, { -4320.0f, 4320.0f } ) );
	AddParam( lyricNudge = ParamRange::Create( "Lyric Nudge", 0.0f, { -1080.0f, 1080.0f } ) );
	AddParam( darken = ParamRange::Create( "Darken", 0.25f, { 0.0f, 1.0f } ) );
	AddParam( blur = ParamRange::Create( "Blur", 40.0f, { 0.0f, 200.0f } ) );
	AddParam( flipH = ParamBool::Create( "Flip Horizontal", true ) );
	AddParam( flipV = ParamBool::Create( "Flip Vertical", false ) );
	AddParam( showLyric = ParamBool::Create( "Show Lyric", true ) );
	// Added in 2.1, after the 2.0 controls, so their indices don't move.
	// Advanced Output slices (names are limited to 16 characters).
	AddParam( aoOn = ParamBool::Create( "Use AO Slices", false ) );
	AddParam( aoMerge = ParamBool::Create( "Merge Touching", true ) );
	// Slots: each picks slices by name and has its own size and position. An empty match turns the slot off.
	for( int i = 0; i < 8; ++i )
	{
		std::string n = "AO " + std::to_string( i + 1 ) + " ";
		AddParam( aoSlots[ i ].match = ParamText::create( n + "Match", "" ) );
		AddParam( aoSlots[ i ].size = ParamRange::Create( n + "Size %", 100.0f, { 0.0f, 400.0f } ) );
		AddParam( aoSlots[ i ].posY = ParamRange::Create( n + "Pos Y %", 0.0f, { -100.0f, 100.0f } ) );
	}
	// How each window is scaled into its region (before the slot's Size %).
	AddParam( aoFit = ParamOption::Create( "AO Fit", { { "Pixel Perfect", 0.0f }, { "Max Width", 1.0f } }, 0 ) );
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

	// Slices, in source-frame px. Mirrors the shader's split: the window is halfH tall and the frame wide.
	const float srcW = (float)pGL->inputTextures[ 1 ]->Width, srcH = (float)pGL->inputTextures[ 1 ]->Height;
	const float sh   = sourceHeight->GetValue();
	const float halfH = 0.5f * ( sh >= 1.0f ? std::min( sh, srcH ) : srcH );
	const float mid   = 0.5f * srcH;
	std::vector< float > xf, clip;
	auto addSlice = [ & ]( float cx, float cy, float scale, float x0, float y0, float x1, float y1 ) {
		if( (int)xf.size() / 4 >= kMaxSlices || scale <= 0.0f )
			return;
		xf.insert( xf.end(), { cx, cy, scale, 0.0f } );
		clip.insert( clip.end(), { x0, y0, x1, y1 } );
	};

	if( aoOn->GetValue() > 0.5f )
	{
		// Slice rects are in composition px; the layer frame is normally the composition, but scale just in case.
		const float fx = srcW / std::max( 1.0f, (float)pGL->inputTextures[ 0 ]->Width );
		const float fy = srcH / std::max( 1.0f, (float)pGL->inputTextures[ 0 ]->Height );
		const auto& slices = aoWatcher.Slices();
		const float sw = sourceWidth->GetValue();
		const float srcContentW = sw >= 1.0f ? std::min( sw, srcW ) : srcW;
		for( const AoSlot& slot : aoSlots )
		for( const auto& r : lyricflip::SelectRegions( slices, slot.match->text, aoMerge->GetValue() > 0.5f ) )
		{
			float x0 = r.x0 * fx, y0 = r.y0 * fy, x1 = r.x1 * fx, y1 = r.y1 * fy;
			float rw = x1 - x0, rh = y1 - y0;
			// Max Width: the largest scale at which the window (srcContentW wide, halfH tall) fits the region.
			// Pixel Perfect: 1:1, unless that doesn't fit. Then the slot's Size %.
			float fit = std::min( rw / srcContentW, rh / halfH );
			if( aoFit->GetValue() < 0.5f )
				fit = std::min( fit, 1.0f );
			float scale = fit * slot.size->GetValue() / 100.0f;
			float winH  = halfH * scale;
			float cy    = 0.5f * ( y0 + y1 ) - slot.posY->GetValue() / 100.0f * 0.5f * ( rh - winH );
			addSlice( 0.5f * ( x0 + x1 ), cy, scale, x0, y0, x1, y1 );
		}
	}
	else
	{
		addSlice( 0.5f * srcW, mid - positionY->GetValue(), 1.0f, 0.0f, 0.0f, srcW, srcH );
	}
	const GLint count = (GLint)( xf.size() / 4 );
	lfShader.Set( "uSliceCount", (int)count );
	if( count > 0 )
	{
		glUniform4fv( glGetUniformLocation( lfShader.GetGLID(), "uSliceXf" ), count, xf.data() );
		glUniform4fv( glGetUniformLocation( lfShader.GetGLID(), "uSliceClip" ), count, clip.data() );
	}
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
