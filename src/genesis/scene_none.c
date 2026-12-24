// SPDX-License-Identifier: GPL-3.0-or-later
/* scene_none.c - for games whose world is not understood yet: only the original picture exists. */
#include "genesis.h"
#include "scene.h"

const bool scene_exists = false;
bool scene_now(SceneWhere *w) { (void)w; return false; }
void scene_frame(void) {}
const bool scene_slows = false;
bool scene_working(void) { return false; }
bool scene_busy(void) { return false; }
bool scene_view(SceneView *v) { (void)v; return false; }
