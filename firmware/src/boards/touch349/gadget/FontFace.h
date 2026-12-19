#pragma once
#include "ClockFaces.h"

// The font clock face (Settings > Clock face): the time in a font of your own, made with tools/fontface/make_face.mjs
// into FontFaceData.h. That file is not in git; a build without it has no font face and the clock keeps the theme's.
bool FontFace_Available();
const char *FontFace_Name();  // the name given to make_face.mjs, "" without the font
// The whole clock page. Keeps the layout of the other faces' right column, so the bell, the alarm's days, hours and
// minutes are tapped in the same places.
void FontFace_Draw(const ClockFace &f);
