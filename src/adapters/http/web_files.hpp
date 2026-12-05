#pragma once

#include "mongoose.h"

// The console's packed files, generated into the build directory by
// tools/pack_web.py from web/: one "/web/<name>.gz" entry per file, then an
// entry whose path is NULL.
extern "C" const struct mg_mem_file picoloco_web_files[];
