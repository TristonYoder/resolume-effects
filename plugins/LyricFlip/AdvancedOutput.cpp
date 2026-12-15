// Reads slice input rectangles from Resolume's Advanced Output setup on disk. See AdvancedOutput.h.
// Copyright (C) 2026 Triston Yoder; 7 & Co. - AGPL-3.0-or-later
#include "AdvancedOutput.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#	include <windows.h>
#	include <shlobj.h>
#else
#	include <stdlib.h>
#endif

namespace fs = std::filesystem;

namespace lyricflip
{
namespace
{
std::string Lower( std::string s )
{
	std::transform( s.begin(), s.end(), s.begin(), []( unsigned char c ) { return (char)std::tolower( c ); } );
	return s;
}

std::string Trim( const std::string& s )
{
	size_t a = s.find_first_not_of( " \t\r\n" );
	if( a == std::string::npos )
		return "";
	size_t b = s.find_last_not_of( " \t\r\n" );
	return s.substr( a, b - a + 1 );
}

std::string DecodeEntities( std::string s )
{
	static const std::pair< const char*, const char* > entities[] = {
		{ "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" }, { "&amp;", "&" } };
	for( const auto& e : entities )
	{
		size_t len = strlen( e.first );
		for( size_t p = s.find( e.first ); p != std::string::npos; p = s.find( e.first, p + 1 ) )
			s.replace( p, len, e.second );
	}
	return s;
}

// The value of attribute `attr` in the tag that starts at `tagStart`, or "" if the tag doesn't have it.
std::string Attr( const std::string& xml, size_t tagStart, const char* attr )
{
	size_t tagEnd = xml.find( '>', tagStart );
	if( tagEnd == std::string::npos )
		return "";
	std::string key = std::string( " " ) + attr + "=\"";
	size_t p        = xml.find( key, tagStart );
	if( p == std::string::npos || p > tagEnd )
		return "";
	p += key.size();
	size_t q = xml.find( '"', p );
	if( q == std::string::npos || q > tagEnd )
		return "";
	return DecodeEntities( xml.substr( p, q - p ) );
}

// The value="" of the first <Param name="paramName" ...> in [from, to).
std::string ParamValue( const std::string& xml, size_t from, size_t to, const char* paramName )
{
	std::string key = std::string( "name=\"" ) + paramName + "\"";
	for( size_t p = xml.find( key, from ); p != std::string::npos && p < to; p = xml.find( key, p + 1 ) )
	{
		size_t tagStart = xml.rfind( '<', p );
		if( tagStart != std::string::npos && xml.compare( tagStart, 6, "<Param" ) == 0 )
			return Attr( xml, tagStart, "value" );
	}
	return "";
}

bool Touching( const Rect& a, const Rect& b )
{
	const float gap = 1.0f;
	return a.x0 <= b.x1 + gap && b.x0 <= a.x1 + gap && a.y0 <= b.y1 + gap && b.y0 <= a.y1 + gap;
}

std::string ReadFile( const std::string& path )
{
	std::ifstream f( path, std::ios::binary );
	if( !f )
		return "";
	std::stringstream ss;
	ss << f.rdbuf();
	return ss.str();
}

int64_t Stamp( const std::string& path )
{
	if( path.empty() )
		return -1;
	std::error_code ec;
	auto t = fs::last_write_time( fs::u8path( path ), ec );
	return ec ? -1 : (int64_t)t.time_since_epoch().count();
}

fs::path DocumentsDir()
{
#ifdef _WIN32
	wchar_t buf[ MAX_PATH ];
	if( SUCCEEDED( SHGetFolderPathW( nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, buf ) ) )
		return fs::path( buf );
	const char* home = std::getenv( "USERPROFILE" );
	return home ? fs::u8path( home ) / "Documents" : fs::path();
#else
	const char* home = std::getenv( "HOME" );
	return home ? fs::u8path( home ) / "Documents" : fs::path();
#endif
}

bool HostIsAvenue()
{
#ifdef _WIN32
	wchar_t buf[ MAX_PATH ];
	DWORD n = GetModuleFileNameW( nullptr, buf, MAX_PATH );
	return n > 0 && Lower( fs::path( buf ).filename().u8string() ).find( "avenue" ) != std::string::npos;
#else
	const char* name = getprogname();
	return name && Lower( name ).find( "avenue" ) != std::string::npos;
#endif
}

std::string PreferencesFile()
{
	if( const char* over = std::getenv( "LYRICFLIP_AO_FILE" ) )
		return over;
	fs::path docs = DocumentsDir();
	if( docs.empty() )
		return "";
	return ( docs / ( HostIsAvenue() ? "Resolume Avenue" : "Resolume Arena" ) / "Preferences" / "AdvancedOutput.xml" ).u8string();
}
}

std::vector< AoSlice > ParseSlices( const std::string& xml )
{
	std::vector< AoSlice > out;
	for( size_t pos = xml.find( "<Slice " ); pos != std::string::npos; pos = xml.find( "<Slice ", pos + 1 ) )
	{
		size_t end = xml.find( "</Slice>", pos );
		if( end == std::string::npos )
			break;

		AoSlice s;
		s.name    = ParamValue( xml, pos, end, "Name" );
		s.enabled = ParamValue( xml, pos, end, "Enabled" ) != "0";

		size_t screenTag = xml.rfind( "<Screen ", pos );
		s.screen         = screenTag == std::string::npos ? "" : Attr( xml, screenTag, "name" );

		size_t r    = xml.find( "<InputRect", pos );
		size_t rEnd = r == std::string::npos ? std::string::npos : xml.find( "</InputRect>", r );
		if( r == std::string::npos || r > end || rEnd == std::string::npos || rEnd > end )
			continue;
		bool any = false;
		s.input  = { 0, 0, 0, 0 };
		for( size_t v = xml.find( "<v ", r ); v != std::string::npos && v < rEnd; v = xml.find( "<v ", v + 1 ) )
		{
			float x = std::strtof( Attr( xml, v, "x" ).c_str(), nullptr );
			float y = std::strtof( Attr( xml, v, "y" ).c_str(), nullptr );
			if( !any )
				s.input = { x, y, x, y };
			s.input.x0 = std::min( s.input.x0, x );
			s.input.y0 = std::min( s.input.y0, y );
			s.input.x1 = std::max( s.input.x1, x );
			s.input.y1 = std::max( s.input.y1, y );
			any        = true;
		}
		if( any && s.input.x1 > s.input.x0 && s.input.y1 > s.input.y0 )
			out.push_back( s );
	}
	return out;
}

std::vector< Rect > SelectRegions( const std::vector< AoSlice >& slices, const std::string& match, bool mergeTouching )
{
	std::vector< std::string > terms;
	std::stringstream ss( Lower( match ) );
	for( std::string t; std::getline( ss, t, ',' ); )
		if( !( t = Trim( t ) ).empty() )
			terms.push_back( t );

	// Terms are whole slice names (quotes around a name are ignored); * matches every slice.
	for( auto& t : terms )
		if( t.size() >= 2 && t.front() == '"' && t.back() == '"' )
			t = Trim( t.substr( 1, t.size() - 2 ) );

	std::vector< Rect > regions;
	for( const auto& s : slices )
	{
		// Disabled slices count too: only the input rectangle is used, and a disabled slice (e.g. one covering a
		// whole screen, kept for reference) still marks a place in the composition.
		std::string name = Lower( Trim( s.name ) );
		bool hit         = false;
		for( const auto& t : terms )
			hit = hit || t == "*" || t == name;
		if( hit )
			regions.push_back( s.input );
	}

	if( mergeTouching )
	{
		for( bool merged = true; merged; )
		{
			merged = false;
			for( size_t i = 0; i < regions.size() && !merged; ++i )
				for( size_t j = i + 1; j < regions.size() && !merged; ++j )
					if( Touching( regions[ i ], regions[ j ] ) )
					{
						Rect& a = regions[ i ];
						const Rect& b = regions[ j ];
						a = { std::min( a.x0, b.x0 ), std::min( a.y0, b.y0 ), std::max( a.x1, b.x1 ), std::max( a.y1, b.y1 ) };
						regions.erase( regions.begin() + j );
						merged = true;
					}
		}
	}
	// Top-to-bottom, left-to-right, so the drawing order doesn't depend on the file's order.
	std::sort( regions.begin(), regions.end(), []( const Rect& a, const Rect& b ) {
		return a.y0 != b.y0 ? a.y0 < b.y0 : a.x0 < b.x0;
	} );
	return regions;
}

const std::vector< AoSlice >& AdvancedOutputWatcher::Slices()
{
	auto now = std::chrono::steady_clock::now();
	if( now >= nextCheck )
	{
		nextCheck = now + std::chrono::seconds( 1 );
		std::string pref = PreferencesFile();
		if( pref != prefPath || Stamp( pref ) != prefStamp || Stamp( presetPath ) != presetStamp )
		{
			prefPath = pref;
			Reload();
		}
	}
	return slices;
}

void AdvancedOutputWatcher::Reload()
{
	prefStamp   = Stamp( prefPath );
	std::string xml = ReadFile( prefPath );
	presetPath.clear();

	// Without a preset, the setup is stored in the preferences file itself.
	if( xml.find( "<Slice " ) == std::string::npos )
	{
		size_t tag = xml.find( "<ScreenSetup" );
		std::string preset = tag == std::string::npos ? "" : Attr( xml, tag, "presetFile" );
		if( !preset.empty() )
		{
			fs::path p = fs::u8path( preset );
			if( !p.has_extension() || Lower( p.extension().u8string() ) != ".xml" )
				p = fs::u8path( preset + ".xml" );
			if( p.is_relative() )
				p = fs::u8path( prefPath ).parent_path().parent_path() / "Presets" / "Advanced Output" / p;
			presetPath = p.u8string();
			xml        = ReadFile( presetPath );
		}
	}
	presetStamp = Stamp( presetPath );
	slices      = ParseSlices( xml );
}
}
