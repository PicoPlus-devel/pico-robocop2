// The splash screen of the graphical menu
#include "menu_gfx.h"
#if FRENS_GFX_MENU
#include "splash_picture.h"
#include "repo_code.h"

void splashPage(MenuGfx::Splash &page)
{
    static const MenuGfx::Credit credits[] = {
        {"Based on", "MAME, B. McPhail"},
        {nullptr, "D. Haywood, C. MacDonald"},
        {nullptr, "D. Best, A. Giles"},
        {"68000", "Karl Stenerud"},
        {"YM2151, YM2203", "J. Burczynski, E. Corvi"},
        {nullptr, "T. Satoh, M. Buffoni"},
        {"Pico port", "@frenskefrens"},
        {"HDMI driver", "fliperama86"},
        {"NES/WII controllers", "@PaintYourDragon"},
        {nullptr, "@adafruit"},
    };
    page.picture = &splashPicture;
    page.clip = &splashPictureClip;
    page.title = "RoboCop 2";
    page.subtitle = "RoboCop 2 arcade emulator";
    page.credits = credits;
    page.creditCount = sizeof(credits) / sizeof(credits[0]);
    page.link = "github.com/PicoPlus-devel/pico-robocop2";
    page.repo = &repoCode;
}
#endif
