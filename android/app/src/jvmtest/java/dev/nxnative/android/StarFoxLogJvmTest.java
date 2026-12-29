package dev.nxnative.android;

/** StarFoxLog on the JVM (dm/tools/tests/test_android_starfox.py): the routes, the stage a level path names, a run's missions, and the saved text */
public final class StarFoxLogJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    private static int routes(String from, String end) { if (from.equals(end)) return 1; int n = 0; for (StarFoxLog.Exit e : StarFoxLog.stage(from).exits) n += routes(e.to, end); return n; }
    public static void main(String[] a) {
        for (StarFoxLog.Stage s : StarFoxLog.STAGES) for (StarFoxLog.Exit e : s.exits) check(StarFoxLog.stage(e.to).col == s.col + 1, s.name + " to " + e.to);
        check(routes("Corneria", "Venom") == 14 && routes("Corneria", "Venom 2") == 11, "25 routes");
        StarFoxLog l = new StarFoxLog(); final int N = StarFoxLog.NORMAL;
        l.enter("Corneria", 1, N); l.enter("Corneria", 2, N); check(l.runs.size() == 1 && l.now().missions.size() == 1, "a retry is the same run");
        l.now().last().hits = 163; check(l.now().last().medal(), "medal");
        l.enter("Sector Y", 3, N); l.enter("Sector Y", 4, N); check(l.now().missions.size() == 2 && l.now().missions.get(0).next.equals("Sector Y"), "an exit goes on");
        l.now().last().hits = 151; l.now().last().back[2] = false; check(!l.now().last().medal(), "a wingmate missing: no medal");
        check(l.now().total() == 314 && l.record() == 314 && l.best("Sector Y", N) == 151 && l.best("Sector Y", StarFoxLog.EXPERT) == -1, "totals");
        check(l.next("sectory_debrief_to_aquas", 5, N).name.equals("Aquas") && l.runs.size() == 1 && l.now().last().next.equals("Aquas"), "next");
        check(StarFoxLog.load(l.save()).save().equals(l.save()), "saved text");
        check(l.next("corneria_debrief_to_corneria", 5, N) == null && l.next("intro_debrief_to_corneria", 5, N) == null && l.next("x", 5, N) == null, "not a way");
        l.enter("Corneria", 6, N); check(l.runs.size() == 2, "Corneria again: a new run");
        // a save continued at Sector Y (the 2.0.703 log): the run has the mission before it, and coming back to the same save goes on with it
        StarFoxLog c = new StarFoxLog(); c.next("corneria_debrief_to_sector_y", 1, N); c.enter("Sector Y", 2, N);
        check(c.runs.size() == 1 && c.now().missions.size() == 2 && c.now().total() == 0, "from a save");
        c.next("corneria_debrief_to_sector_y", 3, N); c.enter("Sector Y", 4, N); check(c.runs.size() == 1 && c.now().missions.size() == 2, "the same save again");
        c.now().last().hits = 120; c.next("sectory_debrief_to_aquas", 5, N); c.enter("Aquas", 6, N); check(c.now().missions.size() == 3, "on from it");
        StarFoxLog o = new StarFoxLog(); o.enter("Zoness", 1, N); check(o.now().missions.size() == 1, "a stage on its own begins a run there");
        check(StarFoxLog.load("5;1;Corneria:163:110").now().mode == StarFoxLog.EXPERT, "the text of build 703");
        check(StarFoxLog.load("junk\n1;0;Nowhere:1:111\n;;\n2;x").runs.isEmpty() && StarFoxLog.load(null).runs.isEmpty(), "damaged text");
        l.drop(); check(l.runs.size() == 1 && l.now().last().stage.equals("Sector Y"), "drop");
        for (StarFoxLog.Stage g : StarFoxLog.STAGES) check(StarFoxGoals.of(g.name).length == 12, "goals of " + g.name);
        check(StarFoxLog.finalBoss("enemies/andross/levels/map_andross") && StarFoxLog.areaOf("enemies/andross/levels/map_andross", "").isEmpty() && StarFoxLog.areaOf("environments/venom2/map_venom_2", "Bolse").equals("Venom 2"), "the last fight");
        check(StarFoxLog.named("sector_y", "").name.equals("Sector Y") && StarFoxLog.named("venom", "Area 6").name.equals("Venom 2") && StarFoxLog.named("tutorial", "") == null, "names");
        String[][] p = {{"environments/corneria/map_corneria", "", "Corneria"}, {"environments/sector_y/map_sector_y", "", "Sector Y"}, {"environments/area6/map_area6", "", "Area 6"},
            {"environments/venom/map_venom", "Area 6", "Venom 2"}, {"environments/venom/map_venom", "Bolse", "Venom"}, {"environments/venom_2/map_venom_2", "", "Venom 2"},
            {"environments/mp/corneria/map_corneria", "", ""}, {"environments/frontend/frontend", "", "menu"}, {"levels/tutorial/map_tutorial", "", "tutorial"}, {"", "", ""}, {null, "", ""}};
        for (String[] x : p) check(StarFoxLog.areaOf(x[0], x[1]).equals(x[2]), x[0] + " is " + StarFoxLog.areaOf(x[0], x[1]));
        System.out.println("ok");
    }
}
