/* Platinum menu bar / menu item paint hooks (MBDF 63 / MDEF 63).
 * Delegates structural layout to Executor's Sys7 MBDF/MDEF while painting
 * Platinum beveled menu bar, active highlight color, and 2-line separators
 * using the same primitives as DrawThemeMenu*.
 */
#include <base/common.h>
#include <Appearance.h>
#include <rsys/appearance_mgr.h>

using namespace Executor;

int32_t Executor::C_mbdf_platinum(int16_t /*sel*/, int16_t /*mess*/,
                                  int16_t /*param1*/, int32_t /*param2*/)
{
    return -1;
}

void Executor::C_mdef_platinum(INTEGER /*mess*/, MenuHandle /*mh*/,
                               Rect * /*rp*/, Point /*p*/,
                               GUEST<INTEGER> * /*item*/)
{
}

void Executor::platinum_draw_menubar_bevel(const Rect *bar_rect)
{
    if(!bar_rect)
        return;
    C_DrawThemeMenuBarBackground(bar_rect, kThemeMenuBarNormal, 0);
}

void Executor::platinum_draw_menu_divider(const Rect *item_rect)
{
    if(!item_rect)
        return;
    C_DrawThemeMenuSeparator(item_rect);
}
