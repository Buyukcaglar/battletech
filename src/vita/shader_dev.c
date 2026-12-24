// SPDX-License-Identifier: GPL-3.0-or-later
/* shader_dev.c - only in the programs that tools/build_vita.py --shaders makes: compiles shaders.h with the system's
 * libshacccg.suprx and keeps the results in DATA/shaders, from where they go to src/vita/shaders. */
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/shacccg.h>
#include <psp2/io/stat.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vita.h"
#include "shaders.h"

extern const char vita_data[];
static SceShaccCgSourceFile file;
static SceShaccCgSourceFile *on_open(const char *name, const SceShaccCgSourceLocation *from, const SceShaccCgCompileOptions *o, const char **err)
{
    (void)name; (void)from; (void)o; (void)err;
    return &file;
}
static void on_release(const SceShaccCgSourceFile *f, const SceShaccCgCompileOptions *o) { (void)f; (void)o; }
static void *get(unsigned n) { return malloc(n); }

const void *shader_compile(int i)
{
    static bool loaded;
    SceShaccCgCompileOptions o;
    SceShaccCgCallbackList cb;
    const SceShaccCgCompileOutput *r;
    const char *macros[2] = {cg_program[i].macro[0], cg_program[i].macro[1]};
    void *d = NULL;
    char p[256];
    FILE *f;
    int k;
    if (!loaded) {
        if (sceKernelLoadStartModule("ur0:data/libshacccg.suprx", 0, NULL, 0, NULL, NULL) < 0 &&
            sceKernelLoadStartModule("ur0:data/external/libshacccg.suprx", 0, NULL, 0, NULL, NULL) < 0) { vita_log("no libshacccg.suprx"); return NULL; }
        sceShaccCgSetDefaultAllocator(get, free);
        loaded = true;
    }
    file.fileName = cg_program[i].name;
    file.text = cg_program[i].text;
    file.size = strlen(file.text);
    sceShaccCgInitializeCompileOptions(&o);
    o.mainSourceFile = cg_program[i].name;
    o.targetProfile = cg_program[i].fragment ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP;
    o.entryFunctionName = "main";
    o.macroDefinitions = macros;
    o.macroDefinitionCount = (macros[0] != NULL) + (macros[1] != NULL);
    o.locale = SCE_SHACCCG_ENGLISH;
    o.useFx = 1;
    o.optimizationLevel = 3;
    o.useFastmath = 1;
    o.warningLevel = 1;
    sceShaccCgInitializeCallbackList(&cb, SCE_SHACCCG_TRIVIAL);
    cb.openFile = on_open;
    cb.releaseFile = on_release;
    r = sceShaccCgCompileProgram(&o, &cb, 0);
    if (!r) { vita_log("shader %s: no result", file.fileName); return NULL; }
    for (k = 0; k < r->diagnosticCount; k++)
        vita_log("shader %s line %d: %s", file.fileName, r->diagnostics[k].location ? (int)r->diagnostics[k].location->lineNumber : 0, r->diagnostics[k].message);
    if (r->programData && r->programSize && (d = memalign(16, r->programSize))) {
        memcpy(d, r->programData, r->programSize);
        snprintf(p, sizeof p, "%sshaders", vita_data);
        sceIoMkdir(p, 0777);
        snprintf(p, sizeof p, "%sshaders/%s.gxp", vita_data, file.fileName);
        if ((f = fopen(p, "wb"))) { fwrite(d, 1, r->programSize, f); fclose(f); }
        vita_log("shader %s: %u bytes", file.fileName, (unsigned)r->programSize);
    }
    sceShaccCgDestroyCompileOutput(r);
    return d;
}
