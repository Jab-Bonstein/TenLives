/* The boot icon of Mac OS X 10.0 is Apple's: it is not in here. cheetah/efi/make_loader.py puts it in while TenLives builds, from BootX on
 * the user's own disc (32x32, 0x00RRGGBB). Without it (have == 0) the screen is just gray. volatile: the compiler must read the real bytes. */
#define HAPPY_BG 0x888888u
static const volatile struct { char tag[16]; uint32_t have, px[32 * 32]; } happy = { "TENLIVES-HAPPY1", 0, { 0 } };
