/* What a program made by tools/recomp/native (link.c, prog_write) tells the runtime about itself: one struct, at the same address in every program.
 * The runtime is then the same bytes in all of them, and what the libraries' part of the tables says stands once, in libs.img. */
#ifndef IMAGE_TX_H
#define IMAGE_TX_H
#include "rt.h"
#define RT_TX 1
struct rt_fnlib { uint32_t lo, hi; const struct rt_fn *fn; uint32_t n; };		/* a library's functions; sorted by lo */
struct rt_exname { uint32_t hash; const char *name; uint32_t addr; };			/* sorted by hash */
struct rt_exlib { const struct rt_exname *v; uint32_t n; };				/* image after image: the first that has a name counts */
struct rt_pef;
struct rt_prog {
    uint32_t entry, nsegs, nimages, nfuncs, nlibs, nexps, npef, ndetours;
    const struct rt_seg *segs; const struct rt_image *images; const uint32_t *inits; const char *const *missing; const char *path;
    const struct rt_fn *funcs; const struct rt_fnlib *libs; const struct rt_exlib *exps; const struct rt_pef *pef;
    const unsigned int (*detours)[2]; const unsigned int *stubs; const uint8_t *blob; uint32_t libs_size; char libs_id[44], guest_id[44];
};
extern const struct rt_prog rt_prog;
#define IMG_ENTRY rt_prog.entry
#define IMG_SEGS rt_prog.segs
#define IMG_IMAGES rt_prog.images
#define IMG_INITS rt_prog.inits
#define IMG_MISSING rt_prog.missing
#define IMG_MISSING_FIRST 1024		/* prog.c MISSING_FIRST */
#define N_IMG_SEGS rt_prog.nsegs
#define N_IMG_IMAGES rt_prog.nimages
static inline uint32_t rt_name_hash(const char *s) { uint32_t h = 2166136261u; for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u; return h; }	/* link.c name_hash */
/* names libSystem / crt may ask _dyld_func_lookup for (cctools-573 dyld): translate.py DYLD_FUNCS */
static const char *const IMG_DYLD_FUNCS[] __attribute__((unused)) = {
    "__dyld_image_count", "__dyld_get_image_header", "__dyld_get_image_vmaddr_slide", "__dyld_get_image_name", "__dyld_lookup_and_bind",
    "__dyld_lookup_and_bind_with_hint", "__dyld_lookup_and_bind_objc", "__dyld_lookup_and_bind_fully", "__dyld_install_handlers",
    "__dyld_link_edit_error", "__dyld_link_module", "__dyld_unlink_module", "__dyld_register_func_for_add_image", "__dyld_register_func_for_remove_image",
    "__dyld_register_func_for_link_module", "__dyld_register_func_for_unlink_module", "__dyld_register_func_for_replace_module",
    "__dyld_get_objc_module_sect_for_module", "__dyld_bind_objc_module", "__dyld_bind_fully_image_containing_address", "__dyld_image_containing_address",
    "__dyld_get_image_header_containing_address", "__dyld_moninit", "__dyld_fork_prepare", "__dyld_fork_parent", "__dyld_fork_child",
    "__dyld_fork_child_final", "__dyld_fork_mach_init", "__dyld_make_delayed_module_initializer_calls", "__dyld_NSNameOfSymbol",
    "__dyld_NSAddressOfSymbol", "__dyld_NSModuleForSymbol", "__dyld_NSLookupAndBindSymbol", "__dyld_NSLookupAndBindSymbolWithHint",
    "__dyld_NSLookupSymbolInModule", "__dyld_NSLookupSymbolInImage", "__dyld_NSMakePrivateModulePublic", "__dyld_NSIsSymbolNameDefined",
    "__dyld_NSIsSymbolNameDefinedWithHint", "__dyld_NSIsSymbolNameDefinedInImage", "__dyld_NSNameOfModule", "__dyld_NSLibraryNameForModule",
    "__dyld_NSAddLibrary", "__dyld_NSAddLibraryWithSearching", "__dyld_NSAddImage", "__dyld__NSGetExecutablePath", "__dyld_launched_prebound",
    "__dyld_all_twolevel_modules_prebound", "__dyld_call_module_initializers_for_dylib", "__dyld_mod_term_funcs",
    "__dyld_install_link_edit_symbol_handlers", 0};
#define N_IMG_DYLD_FUNCS (sizeof(IMG_DYLD_FUNCS) / sizeof(IMG_DYLD_FUNCS[0]))
#endif
