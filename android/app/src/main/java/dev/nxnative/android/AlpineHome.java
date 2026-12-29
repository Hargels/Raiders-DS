package dev.nxnative.android;

import android.graphics.Bitmap;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

/**
 * Alpine's own launcher frame (build 715). Every top page has the same bar: the name, then the pages as words (Games, Settings, Help; L1 and R1 step through them on a
 * controller), and the user at the end. Home shows one game large, the selected one: its name, its state in words, Play (or what the game needs first), its settings and
 * its saves, with its cover beside them; every game is on the shelf below, and Add game is the shelf's last place. Selecting a game on the shelf changes the page above it;
 * pressing the selected one plays it. The tiles, their state checks and the reorder mode are MainActivity's (artTile, check, startMove): this only lays them out.
 */
final class AlpineHome {
    static final int GAMES = 0, SETTINGS = 1, HELP = 2;

    private final MainActivity a;
    private final LinearLayout hero;
    private final TextView name, state, reason;
    private final ProgressBar bar;
    private final Ui.Action play;
    private final LinearLayout buttons, quick;   // quick: the settings changed most, for the selected game (GameSettings.quick)
    private Object quickFor;
    private final ImageView art;
    private final TextView letter;
    private final boolean tall;
    final LinearLayout shelf;
    final View add;
    private MainActivity.TileInfo shown;

    // ---- The bar ----

    /** The bar of the top pages; sel is the page that shows (GAMES, SETTINGS, HELP). On a narrow window the pages' words take a line of their own */
    static LinearLayout bar(MainActivity a, int sel, View user) {
        boolean narrow = a.getResources().getConfiguration().screenWidthDp < 600;
        LinearLayout top = Ui.row(a);
        ImageView logo = Ui.badge(a, 30);
        top.addView(logo);
        TextView word = Ui.wordmark(a, 15);
        LinearLayout.LayoutParams wl = Ui.wrap();
        wl.setMarginStart(Ui.dp(a, 10));
        top.addView(word, wl);
        LinearLayout pages = Ui.row(a);
        boolean pad = HintBar.hasPad(a);
        if (pad) pages.addView(plate(a, "L1"));
        String[] labels = {Tx.s(R.string.alpine_games), Tx.s(R.string.home_settings), Tx.s(R.string.common_help)};
        boolean dot = Updater.dot(a);
        for (int k = 0; k < labels.length; k++) {
            int i = k;
            pages.addView(page(a, labels[k], k == sel, k == SETTINGS && dot, v -> a.topPage(i)), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, Ui.dp(a, 48)));
        }
        if (pad) pages.addView(plate(a, "R1"));
        if (!narrow) {
            LinearLayout.LayoutParams pl = Ui.wrap();
            pl.setMarginStart(Ui.dp(a, 24));
            top.addView(pages, pl);
        }
        top.addView(new View(a), new LinearLayout.LayoutParams(0, 1, 1f));
        if (!narrow && Season.on && SeasonDays.christmas(java.time.LocalDate.now())) {
            TextView hi = Ui.text(a, Tx.s(R.string.alpine_merry_christmas), 16, R.color.bn_accent, 700);
            hi.setSingleLine(true);
            LinearLayout.LayoutParams hl = Ui.wrap();
            hl.setMarginEnd(Ui.dp(a, 14));
            top.addView(hi, hl);
        }
        TextView kind = a.buildKindChip();
        if (kind != null) { LinearLayout.LayoutParams kl = Ui.wrap(); kl.setMarginEnd(Ui.dp(a, 10)); top.addView(kind, kl); }
        top.addView(user, new LinearLayout.LayoutParams(Ui.dp(a, 38), Ui.dp(a, 38)));
        top.setMinimumHeight(Ui.dp(a, 48));
        if (!narrow) return top;
        LinearLayout both = new LinearLayout(a);
        both.setOrientation(LinearLayout.VERTICAL);
        both.addView(top, Ui.fill());
        both.addView(pages, Ui.fill());
        return both;
    }

    /** One page's word in the bar: the one that shows is bright with a line under it; a dot when Settings has an update waiting */
    private static View page(MainActivity a, String label, boolean on, boolean dot, View.OnClickListener l) {
        FrameLayout f = new FrameLayout(a);
        TextView t = Ui.text(a, label, 18, on ? R.color.bn_text : R.color.bn_text_2, on ? 700 : 500);
        t.setGravity(Gravity.CENTER);
        t.setPadding(Ui.dp(a, 14), 0, Ui.dp(a, 14), 0);
        f.addView(t, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));
        if (on) {
            View line = new View(a);
            line.setBackground(Ui.round(Ui.col(a, R.color.bn_banana), Ui.dp(a, 2), 0, 0));
            t.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);   // as wide as the word: a line as wide as its parent would stretch the bar
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(t.getMeasuredWidth() - Ui.dp(a, 28), Ui.dp(a, 3), Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
            lp.bottomMargin = Ui.dp(a, 6);
            f.addView(line, lp);
        }
        if (dot) {
            View d = new View(a);
            d.setBackground(Ui.round(Ui.col(a, R.color.bn_banana), Ui.dp(a, 99), 0, 0));
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(Ui.dp(a, 7), Ui.dp(a, 7), Gravity.TOP | Gravity.END);
            lp.topMargin = Ui.dp(a, 12);
            lp.setMarginEnd(Ui.dp(a, 5));
            f.addView(d, lp);
        }
        f.setForeground(a.ring(12, false));
        f.setClickable(true);
        f.setFocusable(true);
        f.setSelected(on);
        UpdateCheck.Update p = Updater.waiting;
        f.setContentDescription(Tx.s(on ? R.string.common_tab_selected : R.string.common_tab, label) + (dot && p != null ? ", " + Tx.s(R.string.settings_update_ready, p.label()) : ""));
        f.setOnClickListener(v -> { if (!on) l.onClick(v); });
        return f;
    }

    /** A controller button's name on a small plate beside what it does */
    private static TextView plate(MainActivity a, String s) {
        TextView t = Ui.text(a, s, 10, R.color.bn_text_2, 700);
        t.setGravity(Gravity.CENTER);
        t.setIncludeFontPadding(false);
        t.setBackground(Ui.round(0, Ui.dp(a, 5), Ui.col(a, R.color.bn_card_stroke), Ui.dp(a, 1)));
        t.setPadding(Ui.dp(a, 6), Ui.dp(a, 3), Ui.dp(a, 6), Ui.dp(a, 3));
        t.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        return t;
    }

    // ---- Home ----

    /** Builds the page into box (Home's height under the bar): the selected game, and the shelf the tiles go into (shelf) with Add game after them */
    AlpineHome(MainActivity a, LinearLayout box) {
        this.a = a;
        android.content.res.Configuration cf = a.getResources().getConfiguration();
        tall = cf.screenWidthDp < 600;
        box.setGravity(Gravity.TOP);
        box.setPadding(0, 0, 0, 0);
        hero = new LinearLayout(a);
        hero.setOrientation(tall ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        hero.setGravity(tall ? Gravity.CENTER : Gravity.CENTER_VERTICAL);

        LinearLayout words = new LinearLayout(a);
        words.setOrientation(LinearLayout.VERTICAL);
        state = Ui.text(a, "", 16, R.color.bn_text_2, 600);
        state.setSingleLine(true);
        state.setEllipsize(android.text.TextUtils.TruncateAt.END);
        words.addView(state, Ui.fill());
        name = Ui.text(a, "", 32, R.color.bn_text, 700);
        name.setLetterSpacing(-0.015f);
        name.setLineSpacing(0, 1.02f);
        name.setMaxLines(tall ? 2 : 1);
        name.setEllipsize(android.text.TextUtils.TruncateAt.END);
        name.setAutoSizeTextTypeUniformWithConfiguration(17, 30, 1, android.util.TypedValue.COMPLEX_UNIT_SP);
        name.setAccessibilityHeading(true);
        name.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);   // a Latin name on an Arabic page too stands at the page's start
        state.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
        Ui.add(words, name, 2, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, tall ? ViewGroup.LayoutParams.WRAP_CONTENT : Ui.dp(a, 48)));   // (one line in a fixed height: the size follows the name)
        name.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        reason = Ui.text(a, "", 15, R.color.bn_text_2, 400);
        reason.setMaxLines(2);
        reason.setEllipsize(android.text.TextUtils.TruncateAt.END);
        reason.setVisibility(View.GONE);
        reason.setOnClickListener(v -> { if (shown != null) Ui.explain(a, MainActivity.words(shown.st), shown.reason, null).setPositiveButton(android.R.string.ok, null).show(); });   // cut at two lines: a tap shows all of it
        reason.setFocusable(false);
        Ui.add(words, reason, 6);
        bar = Ui.progress(a);
        bar.setMax(1000);
        bar.setVisibility(View.GONE);
        LinearLayout.LayoutParams bl = new LinearLayout.LayoutParams(Ui.dp(a, 320), Ui.dp(a, 8));
        if (tall) bl.width = ViewGroup.LayoutParams.MATCH_PARENT;
        Ui.add(words, bar, 12, bl);
        buttons = Ui.row(a);
        play = Ui.action(a, R.drawable.ic_play, Tx.s(R.string.common_play), Ui.Kind.PRIMARY, v -> primary());
        play.setMinimumHeight(Ui.dp(a, 56));
        play.label.setTextSize(20);
        play.setMinimumWidth(Ui.dp(a, tall ? 116 : 170));
        play.setForeground(a.ring(14, false));
        buttons.addView(play);
        buttons.addView(side(R.string.alpine_game_settings, v -> open(null)));
        buttons.addView(side(R.string.game_saves, v -> open(GameSettings.SAVES)));
        HorizontalScrollView bs = new HorizontalScrollView(a);   // long words in some languages: the buttons then scroll instead of being cut
        bs.setHorizontalScrollBarEnabled(false);
        bs.setClipChildren(false);
        bs.setClipToPadding(false);
        buttons.setPadding(Ui.dp(a, 4), Ui.dp(a, 4), Ui.dp(a, 4), Ui.dp(a, 4));
        bs.addView(buttons);
        LinearLayout.LayoutParams sl = Ui.fill();
        sl.setMarginStart(-Ui.dp(a, 4));
        Ui.add(words, bs, 10, sl);
        quick = Ui.row(a);
        quick.setClipChildren(false);
        Ui.add(words, quick, 10);

        FrameLayout cover = new FrameLayout(a);   // the cover at the end, square, as high as the room allows
        letter = Ui.text(a, "", 64, R.color.bn_text, 700);
        letter.setGravity(Gravity.CENTER);
        letter.setBackgroundColor(Ui.col(a, R.color.bn_tint));
        letter.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        cover.addView(letter, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        art = new ImageView(a);
        art.setScaleType(ImageView.ScaleType.CENTER_CROP);
        art.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        cover.addView(art, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        cover.setOutlineProvider(new android.view.ViewOutlineProvider() {
            @Override public void getOutline(View v, android.graphics.Outline o) { o.setRoundRect(0, 0, v.getWidth(), v.getHeight(), Ui.dp(a, 20)); }
        });
        cover.setClipToOutline(true);
        cover.setElevation(Ui.dp(a, 10));
        if (Season.on) cover.setForeground(new SnowCap(a.getResources().getDisplayMetrics().density));
        cover.setOnClickListener(v -> primary());
        cover.setFocusable(false);
        cover.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
        int side = Ui.dp(a, 200);
        if (tall) {
            hero.addView(cover, new LinearLayout.LayoutParams(side, side));
            Ui.add(hero, words, 20);
        } else {
            hero.addView(words, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
            LinearLayout.LayoutParams cl = new LinearLayout.LayoutParams(side, side);
            cl.setMarginStart(Ui.dp(a, 20));
            cl.setMarginEnd(Ui.dp(a, 6));
            hero.addView(cover, cl);
        }
        hero.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int max = Ui.dp(a, tall ? 260 : 200), room = tall ? (int) ((b - t) * 0.5f) : (b - t) - Ui.dp(a, 16), s = Math.max(Ui.dp(a, 96), Math.min(max, room));
            ViewGroup.LayoutParams p = cover.getLayoutParams();
            if (p.width != s) { p.width = p.height = s; cover.post(() -> cover.setLayoutParams(p)); }
        });
        box.addView(hero, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        HorizontalScrollView hs = new HorizontalScrollView(a);
        hs.setHorizontalScrollBarEnabled(false);
        hs.setOverScrollMode(View.OVER_SCROLL_NEVER);
        hs.setClipToPadding(false);
        hs.setClipChildren(false);
        shelf = Ui.row(a);
        shelf.setClipChildren(false);
        shelf.setClipToPadding(false);
        shelf.setPadding(Ui.dp(a, 4), Ui.dp(a, 6), Ui.dp(a, 4), Ui.dp(a, 6));
        add = addPlace();
        shelf.addView(add, place(true));
        hs.addView(shelf, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.MATCH_PARENT));
        LinearLayout.LayoutParams hl = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Ui.dp(a, SHELF + 16));
        hl.setMarginStart(-Ui.dp(a, 4));   // the first cover stands under the words; its frame is drawn outside it
        hl.bottomMargin = Ui.dp(a, HintBar.hasPad(a) ? 34 : 8);   // the controller's hints stand under the shelf
        box.addView(hs, hl);
    }

    static final int SHELF = 84;

    private LinearLayout.LayoutParams place(boolean first) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(Ui.dp(a, SHELF), Ui.dp(a, SHELF));
        if (!first) lp.setMarginStart(Ui.dp(a, 14));
        return lp;
    }

    /** A game's tile on the shelf, before Add game. The words over its picture are for the large layouts: here the page above says them, the tile keeps the veil and the ring */
    void put(View tile) {
        MainActivity.TileInfo ti = (MainActivity.TileInfo) tile.getTag();
        ti.ot.setVisibility(View.GONE);
        ti.ring.setLayoutParams(new LinearLayout.LayoutParams(Ui.dp(a, 48), Ui.dp(a, 48)));
        tile.setForeground(a.ring(16, true));
        boolean first = shelf.getChildCount() == 1;
        shelf.addView(tile, shelf.getChildCount() - 1, place(first));
        LinearLayout.LayoutParams lp = (LinearLayout.LayoutParams) add.getLayoutParams();
        lp.setMarginStart(Ui.dp(a, 14));
        add.setLayoutParams(lp);
    }

    private View addPlace() {
        LinearLayout l = new LinearLayout(a);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER);
        GradientDrawable g = Ui.round((Ui.col(a, R.color.bn_card) & 0x00FFFFFF) | 0xB0000000, Ui.dp(a, 16), 0, 0);
        g.setStroke(Ui.dp(a, 1.5f), 0x66FFFFFF & Ui.col(a, R.color.bn_text_2) | 0x66000000, Ui.dp(a, 5), Ui.dp(a, 4));
        l.setBackground(Ui.ripple(a, g));
        ImageView i = new ImageView(a);
        i.setImageDrawable(Ui.icon(a, R.drawable.ic_add, R.color.bn_text));
        l.addView(i, new LinearLayout.LayoutParams(Ui.dp(a, 24), Ui.dp(a, 24)));
        TextView t = Ui.text(a, Tx.s(R.string.home_add_game), 13, R.color.bn_text, 600);
        t.setGravity(Gravity.CENTER);
        t.setMaxLines(2);
        t.setPadding(Ui.dp(a, 4), Ui.dp(a, 4), Ui.dp(a, 4), 0);
        l.addView(t);
        l.setForeground(a.ring(16, false));
        l.setContentDescription(Tx.s(R.string.home_add_game));
        l.setClickable(true);
        l.setFocusable(true);
        l.setOnClickListener(v -> a.addGame());
        return l;
    }

    /** No game yet: what to do first, said once, with the one button that does it */
    static View welcome(MainActivity a, LinearLayout box) {
        box.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout l = new LinearLayout(a);
        l.setOrientation(LinearLayout.VERTICAL);
        TextView t = Ui.text(a, Tx.s(R.string.home_add_a_game_to_start), 32, R.color.bn_text, 700);
        t.setLetterSpacing(-0.015f);
        t.setAccessibilityHeading(true);
        l.addView(t);
        Ui.Action b = Ui.action(a, R.drawable.ic_add, Tx.s(R.string.home_add_game), Ui.Kind.PRIMARY, v -> a.addGame());
        b.setForeground(a.ring(14, false));
        Ui.add(l, b, 20, Ui.wrap());
        box.addView(l, Ui.fill());
        return b;
    }

    private View side(int words, View.OnClickListener l) {
        Ui.Action b = Ui.action(a, 0, Tx.s(words), Ui.Kind.TONAL, l);
        b.setMinimumHeight(Ui.dp(a, 56));
        b.setPadding(Ui.dp(a, 18), 0, Ui.dp(a, 18), 0);
        b.label.setTextSize(17);
        ((LinearLayout.LayoutParams) b.label.getLayoutParams()).setMarginStart(0);
        b.setForeground(a.ring(14, false));
        LinearLayout.LayoutParams lp = Ui.wrap();
        lp.setMarginStart(Ui.dp(a, 10));
        b.setLayoutParams(lp);
        return b;
    }

    // ---- The selected game ----

    /** The game a tile stands for is the one the page is about */
    void show(MainActivity.TileInfo ti) {
        if (ti == null) return;
        boolean other = shown != ti;
        shown = ti;
        if (other && Season.alpinist) {   // a mark of the compass ring for each place on the shelf
            View t = ti.tile;
            while (t != null && t.getParent() != shelf) t = t.getParent() instanceof View ? (View) t.getParent() : null;
            if (t != null) a.heading(-30f * shelf.indexOfChild(t));
        }
        update(ti);
        if (other && a.getWindow().getDecorView().isLaidOut() && android.animation.ValueAnimator.areAnimatorsEnabled()) {
            hero.setAlpha(0.35f);
            hero.animate().alpha(1f).setDuration(160).start();
        }
    }

    /** The words, the button and the picture again: a check ended, the job moved, the cover was read (nothing when another game is shown) */
    void update(MainActivity.TileInfo ti) {
        if (ti != shown) return;
        if (!ti.name.contentEquals(name.getText())) name.setText(ti.name);
        String words = MainActivity.words(ti.st);
        int color = ti.st.getCurrentTextColor();
        if (ti.work) { words = ti.workLine == null ? Tx.s(R.string.common_preparing) : ti.workLine; color = Ui.col(a, R.color.bn_banana); }
        android.text.SpannableString s = new android.text.SpannableString("●  " + words + (ti.version == null || ti.version.isEmpty() ? "" : "   ·   " + ti.version));
        s.setSpan(new android.text.style.ForegroundColorSpan(color), 0, 1, 0);
        s.setSpan(new android.text.style.RelativeSizeSpan(0.75f), 0, 1, 0);
        state.setText(s);
        state.setContentDescription(words);
        String why = ti.work || ti.reason == null ? "" : ti.reason;
        reason.setText(why);
        reason.setVisibility(why.isEmpty() ? View.GONE : View.VISIBLE);
        boolean soft = (MainActivity.kindOf(ti.st) & MainActivity.ST_WORKING) != 0;
        bar.setVisibility(ti.work || soft ? View.VISIBLE : View.GONE);
        float p = ti.work ? ti.progress : a.shaderShare(ti.st);
        bar.setIndeterminate(p < 0);
        if (p >= 0) bar.setProgress(Math.round(1000 * p));
        String need = ti.act == null ? "" : ti.act.label.getText().toString();
        play.setText(ti.work ? Tx.s(R.string.common_details) : need.isEmpty() ? Tx.s(R.string.common_play) : need);
        play.setIcon(ti.work ? 0 : need.isEmpty() ? R.drawable.ic_play : R.drawable.ic_build);
        play.setVisibility(ti.work || ti.act != null ? View.VISIBLE : View.GONE);   // a game this version cannot run: its settings and saves stay in reach
        for (int k = 1; k < buttons.getChildCount(); k++) buttons.getChildAt(k).setVisibility(ti.game == null ? View.GONE : View.VISIBLE);
        Bitmap b = ti.tile == null ? null : Ui.tileBitmap(ti.tile);
        art.setImageBitmap(b);
        letter.setText(b != null || ti.tile == null ? "" : ti.tile.getText());
        a.backdrop(b);
        if (quickFor != ti) { quickFor = ti; quick(ti, -1); }
        quick.setVisibility(quick.getChildCount() == 0 || !why.isEmpty() || bar.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE);   // a game that cannot start yet says what it needs in their place
    }

    /** The selected game's quick settings: up to three cells, each changed with its arrows; focus: the cell that has the controller's focus after a change, -1 for none */
    private void quick(MainActivity.TileInfo ti, int focus) {
        quick.removeAllViews();
        java.util.List<Ui.Setting> l = ti.game == null ? new java.util.ArrayList<>() : GameSettings.quick(a, ti.game, () -> {
            int at = -1;
            for (int k = 0; k < quick.getChildCount(); k++) if (quick.getChildAt(k).isFocused()) at = k;
            quick(ti, at);
            quick.removeCallbacks(recheck);
            quick.postDelayed(recheck, 900);   // a resolution can need something first (Prepare): the state says so once the arrows rest
        });
        for (int k = 0; k < l.size(); k++) {
            View c = Ui.cell(a, l.get(k));
            c.setDefaultFocusHighlightEnabled(false);
            LinearLayout.LayoutParams lp = Ui.weight();
            if (k > 0) lp.setMarginStart(Ui.dp(a, 8));
            quick.addView(c, lp);
        }
        if (focus >= 0 && focus < quick.getChildCount()) quick.getChildAt(focus).requestFocus();
    }
    private final Runnable recheck = () -> { if (shown != null && shown.again != null) shown.again.run(); };

    /** What the big button says: the hint bar's word for A */
    String action() { return play.getVisibility() == View.VISIBLE ? play.label.getText().toString() : Tx.s(R.string.hint_open); }

    /** The selected game's first action: play it, or do what it needs before that; while it is being prepared, the job's sheet */
    void primary() {
        if (shown == null) return;
        if (shown.work) Ondevice.sheet(a);
        else if (shown.act != null) shown.act.performClick();
        else open(null);
    }

    private void open(String tab) {
        if (shown != null && shown.game != null) GameSettings.open(a, shown.game, tab);
    }

    static Drawable ring(MainActivity a, int radiusDp, boolean withSelected) {
        StateListDrawable s = new StateListDrawable();
        int c = Ui.col(a, R.color.bn_banana);
        s.addState(new int[]{android.R.attr.state_focused}, frame(a, radiusDp, 0xFFFFFFFF, 3));
        if (withSelected) s.addState(new int[]{android.R.attr.state_selected}, frame(a, radiusDp, c, 3));
        s.addState(new int[]{android.R.attr.state_pressed}, Ui.round(0x22000000, Ui.dp(a, radiusDp), 0, 0));
        return s;
    }

    /** A frame drawn just outside the view, so it never covers the picture or the words it is around */
    private static Drawable frame(MainActivity a, int radiusDp, int color, int widthDp) {
        int out = Ui.dp(a, widthDp + 1);
        return new android.graphics.drawable.InsetDrawable(Ui.round(0, Ui.dp(a, radiusDp + widthDp + 1), color, Ui.dp(a, widthDp)), -out);
    }
}
