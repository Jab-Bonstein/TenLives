/* The program's own tables (its generated image.h) under the names runtime/shared/image_ext.h uses: the only part of the runtime that is still
 * compiled for each program. rt_core.c and rt_host_i386.c are then the same object for all of them. */
#include "rt.h"
#define static		/* image.h says "static const struct rt_seg IMG_SEGS[]" */
#define IMG_SEGS rt_img_segs
#define IMG_IMAGES rt_img_images
#define IMG_EXPORTS rt_img_exports
#define IMG_INITS rt_img_inits
#define IMG_MISSING rt_img_missing
#define IMG_DYLD_FUNCS rt_img_dyld
#include "image.h"
#undef static
_Static_assert(IMG_MISSING_FIRST == 1024, "runtime/shared/image_ext.h has another IMG_MISSING_FIRST");
const uint32_t rt_img_entry = IMG_ENTRY;
#define N(a) (sizeof(a) / sizeof(a[0]))
const uint32_t rt_img_nsegs = N(IMG_SEGS), rt_img_nimages = N(IMG_IMAGES), rt_img_nexports = N(IMG_EXPORTS), rt_img_ndyld = N(IMG_DYLD_FUNCS);
const char rt_guest_path[] = GUEST_PATH;
