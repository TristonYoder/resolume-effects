// Reads slice input rectangles from Resolume's Advanced Output setup on disk.
// Copyright (C) 2026 Triston Yoder; 7 & Co. - AGPL-3.0-or-later
//
// FFGL gives a plugin no access to Advanced Output, so this reads the files Resolume writes:
//   <Documents>/Resolume Arena/Preferences/AdvancedOutput.xml   names the active preset (presetFile="...")
//   <Documents>/Resolume Arena/Presets/Advanced Output/<preset>.xml   holds the screens and slices
// (Resolume Avenue when the host is Avenue.) The environment variable LYRICFLIP_AO_FILE overrides the first
// path; it is used by the tests.
#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace lyricflip
{
struct Rect
{
	float x0, y0, x1, y1;  // composition pixels, y from the top
};

struct AoSlice
{
	std::string screen, name;
	bool enabled;
	Rect input;  // bounding box of the slice's input shape
};

// Parses every <Slice> of an Advanced Output XML document (screens, polygons and masks are ignored).
std::vector< AoSlice > ParseSlices( const std::string& xml );

// Slices selected by a comma-separated list of slice names (whole names, case-insensitive; quotes are ignored).
// * matches every slice. An empty match selects nothing. Disabled slices are included.
std::vector< Rect > SelectRegions( const std::vector< AoSlice >& slices, const std::string& match, bool mergeTouching );

// Finds and caches the active setup; re-reads it at most once a second, when a file's time stamp changes.
class AdvancedOutputWatcher
{
public:
	const std::vector< AoSlice >& Slices();

private:
	void Reload();

	std::vector< AoSlice > slices;
	std::chrono::steady_clock::time_point nextCheck{};
	std::string prefPath, presetPath;
	int64_t prefStamp = -1, presetStamp = -1;
};
}
