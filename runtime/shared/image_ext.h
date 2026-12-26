/* The tables of the program (segments, images, exports ...) when the runtime is compiled once for all programs. tools/recomp/post.py turns a
 * program's image.h into them. The old way, with the program's own image.h compiled into rt_core.c, is still used for LaunchCFMApp. */
#ifndef IMAGE_EXT_H
#define IMAGE_EXT_H
#include "rt.h"
extern const uint32_t rt_img_entry, rt_img_nsegs, rt_img_nimages, rt_img_nexports, rt_img_ndyld;
extern const struct rt_seg rt_img_segs[];
extern const struct rt_image rt_img_images[];
extern const struct rt_export rt_img_exports[];
extern const uint32_t rt_img_inits[];
extern const char *const rt_img_missing[], *const rt_img_dyld[];
extern const char rt_guest_path[];
#define IMG_ENTRY rt_img_entry
#define IMG_SEGS rt_img_segs
#define IMG_IMAGES rt_img_images
#define IMG_EXPORTS rt_img_exports
#define IMG_INITS rt_img_inits
#define IMG_MISSING rt_img_missing
#define IMG_DYLD_FUNCS rt_img_dyld
#define IMG_MISSING_FIRST 1024		/* post.py checks that it is the translator's */
#define N_IMG_SEGS rt_img_nsegs
#define N_IMG_IMAGES rt_img_nimages
#define N_IMG_EXPORTS rt_img_nexports
#define N_IMG_DYLD_FUNCS rt_img_ndyld
#endif
