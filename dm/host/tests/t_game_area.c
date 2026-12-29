// game_area.h: Star Fox's own log lines (2.0.700 and 2.0.703 runs), in their order
#include "../game_area.h"
#include <assert.h>
#define P "note: game-0-package: "
#define O "/out/ship_data/switch2/out/data/eclipse/"
#define L(s) game_area_line(&a, s, sizeof(s) - 1)
#define EV(s) (!strcmp(a.ev[a.seq % GA_KEEP], s))
int main(void) {
    game_area a = {0}; char t[1024];
    game_area_text(&a, t, sizeof t); assert(!t[0]);
    assert(!L("vpackage.impl.c(988): " P "Loading " O "levels/global.level.package_list (0000004022688678)"));
    assert(!L(P "Loading " O "ui/tutorial/prologue_cin.level.package_list (0000004023e62c70)"));
    assert(L(P "Loading with async hint " O "environments/frontend/frontend.level.package_list (1)") && EV("level environments/frontend/frontend"));
    assert(L(P "Loading with async hint " O "cinematics/mission_01/corneria_debrief/corneria_debrief_to_sector_y/game_assets/levels/corneria_debrief_to_sector_y_cin.level.package_list (2)")
           && EV("next corneria_debrief_to_sector_y"));
    assert(!L(P "Async hint using " O "cinematics/mission_01/corneria_debrief/corneria_debrief_to_sector_y/game_assets/levels/corneria_debrief_to_sector_y_briefing_stage.level.package_list (3)"));
    assert(!L(P "Unloading /data/eclipse/cinematics/mission_01/corneria_debrief/corneria_debrief_to_sector_y/game_assets/levels/corneria_debrief_to_sector_y_cin.level.package (2)"));
    assert(L(P "Unloading /data/eclipse/environments/frontend/frontend.level.package (1)") && EV("left"));
    assert(L(P "Loading " O "environments/sector_y/map_sector_y.level.package_list (4)") && EV("level environments/sector_y/map_sector_y"));
    assert(!L(P "Loading with async hint " O "ui/mission_results/mission_results_wingmate_status.level.package_list (5)"));
    assert(L(P "Loading with async hint " O "ui/mission_results/mission_results_location_sector_y.level.package_list (6)") && EV("result sector_y"));
    assert(L(P "Unloading /data/eclipse/environments/sector_y/map_sector_y.level.package (4)"));
    assert(L(P "Loading " O "environments/frontend/frontend.level.package_list (7)"));
    assert(L(P "Loading with async hint " O "cinematics/sectory/sectory_debrief/sectory_debrief_to_aquas/game_assets/levels/sectory_debrief_to_aquas_cin.level.package_list (8)")
           && EV("next sectory_debrief_to_aquas") && a.seq == 8);
    game_area_text(&a, t, sizeof t); assert(!strncmp(t, "1 level environments/frontend/frontend\n2 next corneria_debrief_to_sector_y\n3 left\n", 60) && strstr(t, "\n8 next sectory_debrief_to_aquas\n"));
    assert(L(P "Loading " O "environments/aquas/map_aquas.level.package_list (9)"));
    game_area_text(&a, t, sizeof t); assert(!strncmp(t, "2 next", 6));
    char s[20]; game_area_text(&a, s, sizeof s); assert(strlen(s) < sizeof s);
    unsigned q = a.seq; assert(!L("") && !L("package: ") && !L("package: Loading ") && !L("package: Loading /data/") && !L("package: Loading /data/x/map_.level") && a.seq == q);
    puts("game_area: ok"); return 0;
}
