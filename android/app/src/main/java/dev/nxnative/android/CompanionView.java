package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.speech.tts.TextToSpeech;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.FileInputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Optional OLED-dark "Alpine Notes" dual-screen companion shown on the secondary display:
 * live GameDataMgr HUD sync (Hearts, Magic, Rupees, Gold Skulltulas, Pouch), 60 FPS live
 * camera tracking on runtime RomFS area/dungeon maps, era-aware collectible filters,
 * waypoint guidance + optional TTS voice hints, Ocarina songbook, and per-area quick notes.
 */
final class CompanionView extends FrameLayout {
    private static final int BG_ROOT     = 0xFF1A110B;
    private static final int BG_CARD     = 0xFF2A1D13;
    private static final int BG_CARD_ALT = 0xFF332416;
    private static final int BG_CHIP     = 0xFF3A2A1A;
    private static final int STROKE_DIM  = 0xFF5C4426;
    private static final int STROKE_GOLD = 0x66D4AF37;
    private static final int TEXT_MAIN   = 0xFFF9EED6;
    private static final int TEXT_MUTED  = 0xFFC2AC86;
    private static final int ACCENT_GOLD = 0xFFE7B95C;
    private static final int ACCENT_HEART= 0xFFEF5B73;
    private static final int ACCENT_DONE = 0xFF3FD48E;
    private static final int ACCENT_BOTH = 0xFF38BDF8;
    private static final int ACCENT_BLUE = 0xFF60A5FA;
    private static final int ACCENT_CYAN = 0xFFF6D78B;
    private static final int ACCENT_AMBER= 0xFFF59E0B;
    private static final int ACCENT_UPG  = 0xFFC084FC;
    private static final int ACCENT_BEAN = 0xFF86D45A;   // (build 693) Magic Bean patches

    private static final int TAB_RADAR = 0;      // Live Navigation
    private static final int TAB_MAP = 1;        // World Overview
    private static final int TAB_SKULLTULAS = 2; // 100 Gold Skulltulas
    private static final int TAB_HEARTS = 3;     // 36 Heart Pieces
    private static final int TAB_NOTES = 4;      // Stats, Milestones, Songs & Quick Notes

    private static final int FILTER_REMAINING = 0;
    private static final int FILTER_ALL = 1;
    private static final int FILTER_CHILD = 2;
    private static final int FILTER_ADULT = 3;
    private static final int FILTER_NIGHT = 4;

    private final SharedPreferences prefs;
    private final String titleId;
    private final String titleKey;

    private int activeTab = TAB_MAP;
    private int activeFilter = FILTER_REMAINING;
    private String selectedRegionId = null;
    private boolean dimmed = false;

    // Live telemetry state (polled from Native.ootTelemetry() + caption.sav fallback)
    private boolean liveOk = false;
    private int liveRupees = 0, liveLife = 0, liveMaxLife = 0, liveMagic = 0, liveMaxMagic = 0;
    private int liveSk = -1;
    private int liveArr = 0, liveBmb = 0, liveChu = 0, liveNut = 0, liveSed = 0, liveStk = 0, liveBean = 0;
    private boolean livePosOk = false;
    private float liveX = 0f, liveY = 0f, liveZ = 0f, liveYaw = 0f;
    private float drawX = 0f, drawZ = 0f, drawYaw = 0f;
    private boolean drawPosInit = false;
    // Exact 1:1 minimap UV coordinates read directly from the game's ui2d map + Link arrow panes
    private boolean liveUvOk = false;
    private float liveU = 0.5f, liveV = 0.5f, liveUvYaw = 0f;
    private float drawU = 0.5f, drawV = 0.5f, drawUvYaw = 0f;
    private boolean drawUvInit = false;
    private final float[] uvTrailU = new float[MAX_TRAIL];
    private final float[] uvTrailV = new float[MAX_TRAIL];
    private int uvTrailCount = 0;
    private String liveAreaRaw = "";
    private final java.util.HashMap<String, String> liveMapByRegion = new java.util.HashMap<>();
    private String liveRegionId = null;
    private boolean adultTimeline = true;
    private long lastCaptionCheckMs = 0L;

    // Breadcrumb trail for the live top-down radar
    private static final int MAX_TRAIL = 180;
    private final float[] trailX = new float[MAX_TRAIL];
    private final float[] trailZ = new float[MAX_TRAIL];
    private int trailCount = 0;
    private float radarRange = 80f;
    private int pulseTick = 0;
    private float drawnU = -1f, drawnV = -1f, drawnYaw = 0f; private int idlePolls;   // (the UI thread) what the map tabs last drew Link at

    private final TextView syncBadge;
    private final TextView skCounter;
    private final TextView hpCounter;
    private final TextView rupeeBadge;
    private final TextView guideToggleBtn;
    private final TextView liveStrip;
    private boolean fullGuideMode = false;
    private final OotGuide guide = new OotGuide();     // (build 763) how much of all this the player wants to see, and what they have reached
    private final TextView[] tabBtns = new TextView[5];
    private final HorizontalScrollView filterBarScroll;
    private final LinearLayout filterBar;

    private final LinearLayout mapContainer;
    private final OverworldMapView mapView;
    private final TextView mapModeBtn;
    private final TextView liveFollowBtn;
    private final TextView areaCollectiblesBtn;
    private final ScrollView areaCollectiblesScroll;
    private final LinearLayout areaCollectiblesList;
    private final TextView timelineToggleBtn;
    private final TextView regionTitle;
    private final TextView regionStats;
    private final TextView regionAreaBtn;
    private final TextView regionSkBtn;
    private final TextView regionHpBtn;
    private final TextView regionDoneBtn;

    private final ExecutorService mapExec = Executors.newSingleThreadExecutor();
    private boolean areaMapMode = false;
    private boolean followLiveArea = true;
    private boolean showAreaCollectibles = true;
    private String areaMapPath = null;
    private Bitmap areaMapBmp = null;
    private boolean areaMapLoading = false;
    private String areaMapError = null;
    private boolean areaBoundsInit = false;
    private float areaMinX, areaMaxX, areaMinZ, areaMaxZ;

    // Runtime RomFS pins & exact orthographic map bounds (loaded on-device from MapParam + MapCaptureInfo)
    private static final class RomfsPin {
        final char kind; // 'S'=Skulltula, 'H'=Heart, 'F'=Great Fairy, 'U'=Upgrade/Minigame, 'T'=Dungeon Chest
        final float u, v, y;
        final int floor, icon, done; // done: 1=collected, 0=uncollected, -1=unknown
        final String idHex;
        RomfsPin(char kind, float u, float v, int floor, int icon, int done, float y, String idHex) {
            this.kind = kind; this.u = u; this.v = v; this.floor = floor;
            this.icon = icon; this.done = done; this.y = y; this.idHex = idHex;
        }
    }
    private final java.util.ArrayList<RomfsPin> romfsPins = new java.util.ArrayList<>();
    private boolean mapProjOk = false;
    private float mapProjCx, mapProjCz, mapProjW, mapProjH;
    private int mapBaseFloor = 0, mapFloorCount = 0;
    private final float[] mapFloorY = new float[8];
    private int selectedFloorFilter = -1; // -1 = All floors
    private String romfsPinsBanc = null;
    private long lastPinsRefreshMs = 0L;
    private boolean pinShowSk = true, pinShowHp = true, pinShowUp = true, pinShowChest = false;
    private boolean pinHideCollected = false;
    private RomfsPin selectedRomfsPin = null;
    private static final int MAX_DRAW_PINS = 128;
    private final RomfsPin[] layPins = new RomfsPin[MAX_DRAW_PINS];
    private final float[] layBaseX = new float[MAX_DRAW_PINS];
    private final float[] layBaseY = new float[MAX_DRAW_PINS];
    private final float[] layDrawX = new float[MAX_DRAW_PINS];
    private final float[] layDrawY = new float[MAX_DRAW_PINS];
    private final boolean[] layOtherFloor = new boolean[MAX_DRAW_PINS];

    private final LinearLayout radarContainer;
    private final LiveRomfsMapView radarView;
    private final LinearLayout lostWoodsCard;
    private final TextView lostWoodsHeadingBadge;
    private final TextView lostWoodsRouteTitle;
    private final TextView lostWoodsRouteTip;
    private final LinearLayout lostWoodsStepsRow;
    private final LinearLayout lostWoodsList;
    private final TextView lostWoodsToggleBtn;
    private boolean showLostWoodsMaze = true;
    private int lostWoodsSelected = 0;
    private final LinearLayout liveSideList;
    private final TextView liveSideHeader;
    private final View liveProgressFill;
    private final TextView liveProgressPct;
    private final LinearLayout liveFilterRow;
    private final LinearLayout hintDetailCard;
    private final TextView hintDetailTitle;
    private final TextView hintDetailReq;
    private final TextView hintDetailBody;
    private final TextView hintDetailDoneBtn;
    private final TextView hintDetailSpeakBtn;
    private final TextView radarInfo;
    private final TextView liveReturnBtn;
    private final TextView radarZoomBtn;
    private final TextView livePinDoneBtn;
    private String selectedPinId = null;
    private boolean hintExpanded = false;
    private boolean liveShowAllPins = false;
    private boolean liveEraOnly = false;
    private boolean liveNightOnly = false;
    private int liveKindFilter = -1; // -1 all, 0 SK, 1 HP
    private String lastLiveSideKey = "";

    private final ScrollView listScroll;
    private final LinearLayout listContainer;
    private final ScrollView notesScroll;
    private final LinearLayout notesContainer;
    private final TextView dimOverlay;

    private final long sessionStartMs = System.currentTimeMillis();
    private float sessionDistM = 0f;
    private float lastDistX = 0f, lastDistZ = 0f;
    private boolean hasLastDist = false;
    private long lastNotesRefreshMs = 0L;
    private TextToSpeech tts = null;
    private boolean ttsReady = false;
    private String pendingSpeech = null;

    private final Runnable poller = new Runnable() {
        @Override public void run() {
            if (!isAttachedToWindow()) return;
            if (!dimmed) pollTelemetry();
            // The map tabs 16 times a second (30 until build 772: more than half a CPU core and a share of the GPU the game was short of, for a pointer that moves a few pixels);
            // the lists 2.5 times
            long delayMs = (activeTab == TAB_RADAR || activeTab == TAB_MAP) ? 60L : 400L;
            postDelayed(this, delayMs);
        }
    };

    CompanionView(Context ctx, String titleId) {
        super(ctx);
        this.titleId = titleId != null ? titleId : "default";
        this.prefs = ctx.getSharedPreferences("alpine_companion", Context.MODE_PRIVATE);
        { float k0 = prefs.getFloat("text_scale", 1f); textScale = (k0 >= 0.9f && k0 <= 2.1f) ? k0 : 1f; }
        this.titleKey = this.titleId + "_";
        this.fullGuideMode = prefs.getBoolean("guide_full_mode", false);
        if (prefs.contains(titleKey + "guide")) guide.load(prefs.getString(titleKey + "guide", "")); else { guide.seed(this::isDone); keepGuide(); }
        if (guide.level != OotGuide.FULL) adultTimeline = prefs.getBoolean(titleKey + "era_adult", false);   // (never an adult map before there is an adult)
        showLostWoodsMaze = guide.level == OotGuide.FULL;
        setBackgroundColor(BG_ROOT);

        LinearLayout root = new LinearLayout(ctx);
        root.setOrientation(LinearLayout.VERTICAL);
        // (build 676) the old tab layout is still built, so the methods that update it keep working, but buildShell() lays out the screen

        // 1. Header bar: subtle obsidian gradient + gold bottom accent hairline
        LinearLayout header = new LinearLayout(ctx);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        GradientDrawable hdrBg = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{0xFF171E2C, 0xFF0E131D});
        header.setBackground(hdrBg);
        header.setPadding(dp(10), dp(7), dp(10), dp(7));

        syncBadge = pillText(ctx, TEXT_MUTED, BG_CHIP);
        syncBadge.setText("\u25CB SYNC");
        skCounter = pillText(ctx, ACCENT_GOLD, 0x22E5BD57);
        hpCounter = pillText(ctx, ACCENT_HEART, 0x22EF5B73);
        rupeeBadge = pillText(ctx, ACCENT_DONE, 0x203FD48E);
        rupeeBadge.setVisibility(View.GONE);

        LinearLayout.LayoutParams badgeLp = new LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        badgeLp.rightMargin = dp(5);
        header.addView(syncBadge, badgeLp);
        header.addView(skCounter, badgeLp);
        header.addView(hpCounter, badgeLp);
        header.addView(rupeeBadge, badgeLp);

        View spacer = new View(ctx);
        header.addView(spacer, new LinearLayout.LayoutParams(0, 1, 1f));

        guideToggleBtn = pillText(ctx, fullGuideMode ? ACCENT_GOLD : ACCENT_CYAN,
                fullGuideMode ? 0x26E5BD57 : 0x2238D9F5);
        guideToggleBtn.setText(fullGuideMode ? "\uD83D\uDCD6 Full Guide" : "\uD83D\uDCA1 Hints");
        guideToggleBtn.setOnClickListener(v -> toggleGuideMode());
        header.addView(guideToggleBtn, badgeLp);

        TextView dimBtn = pillText(ctx, TEXT_MUTED, BG_CHIP);
        dimBtn.setText("\u263D Dim");
        dimBtn.setOnClickListener(v -> setDimmed(true));
        header.addView(dimBtn);
        root.addView(header, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        // Subtle antique-gold hairline accent under header
        View hdrRule = new View(ctx);
        hdrRule.setBackgroundColor(0x44D4AF37);
        root.addView(hdrRule, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(1)));

        // 1b. Live area + pouch strip (shown when live telemetry or save area is available)
        liveStrip = new TextView(ctx);
        liveStrip.setBackgroundColor(0xFF0E131D);
        liveStrip.setTextColor(TEXT_MUTED);
        tsSp(liveStrip, 10.5f);
        liveStrip.setPadding(dp(10), dp(4), dp(10), dp(4));
        liveStrip.setSingleLine(true);
        liveStrip.setEllipsize(TextUtils.TruncateAt.END);
        liveStrip.setVisibility(View.GONE);
        liveStrip.setOnClickListener(v -> jumpToLiveRegion());
        root.addView(liveStrip, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        // 2. Sleek segmented-pill tab dock (Nav | World | Skulltulas | Hearts | Notes)
        LinearLayout tabsWrap = new LinearLayout(ctx);
        tabsWrap.setOrientation(LinearLayout.HORIZONTAL);
        tabsWrap.setBackgroundColor(BG_ROOT);
        tabsWrap.setPadding(dp(8), dp(6), dp(8), dp(4));

        LinearLayout tabs = new LinearLayout(ctx);
        tabs.setOrientation(LinearLayout.HORIZONTAL);
        tabs.setBackground(roundRect(0xFF10151F, STROKE_DIM, dp(10)));
        tabs.setPadding(dp(3), dp(3), dp(3), dp(3));
        String[] labels = {"\u27A4 Nav", "World", "Skulltulas", "Hearts", "\u2726 Notes"};
        for (int i = 0; i < 5; i++) {
            final int idx = i;
            TextView tb = new TextView(ctx);
            tb.setText(labels[i]);
            tsSp(tb, 11.5f);
            tb.setTypeface(Typeface.DEFAULT_BOLD);
            tb.setGravity(Gravity.CENTER);
            tb.setPadding(dp(4), dp(6), dp(4), dp(6));
            tb.setOnClickListener(v -> selectTab(idx));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
            if (i > 0) lp.leftMargin = dp(3);
            tabs.addView(tb, lp);
            tabBtns[i] = tb;
        }
        tabsWrap.addView(tabs, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        root.addView(tabsWrap, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        // 3. Filter strip (checklist tabs only)
        filterBarScroll = new HorizontalScrollView(ctx);
        filterBarScroll.setHorizontalScrollBarEnabled(false);
        filterBar = new LinearLayout(ctx);
        filterBar.setOrientation(LinearLayout.HORIZONTAL);
        filterBar.setPadding(dp(10), dp(2), dp(10), dp(6));
        filterBarScroll.addView(filterBar);
        root.addView(filterBarScroll, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        // 4. Content stack
        FrameLayout content = new FrameLayout(ctx);
        root.addView(content, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        // 4a. World Map view (actual Child/Adult remake maps) + one-thumb zoom controls + bottom region card
        mapContainer = new LinearLayout(ctx);
        mapContainer.setOrientation(LinearLayout.VERTICAL);
        FrameLayout mapFrame = new FrameLayout(ctx);
        mapView = new OverworldMapView(ctx);
        mapFrame.addView(mapView, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        LinearLayout topLeftRow = new LinearLayout(ctx);
        topLeftRow.setOrientation(LinearLayout.HORIZONTAL);
        topLeftRow.setGravity(Gravity.CENTER_VERTICAL);

        mapModeBtn = pillText(ctx, ACCENT_CYAN, 0xDD0B0E14);
        mapModeBtn.setText("In-Game Map \u2197");
        mapModeBtn.setOnClickListener(v -> toggleAreaMapMode());
        topLeftRow.addView(mapModeBtn);

        liveFollowBtn = pillText(ctx, ACCENT_CYAN, 0xDD0B0E14);
        liveFollowBtn.setText("Live \u25CF");
        liveFollowBtn.setOnClickListener(v -> toggleFollowLive());
        LinearLayout.LayoutParams tlRowLp = new LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        tlRowLp.leftMargin = dp(5);
        topLeftRow.addView(liveFollowBtn, tlRowLp);

        areaCollectiblesBtn = pillText(ctx, ACCENT_GOLD, 0xDD0B0E14);
        areaCollectiblesBtn.setText("SK/HP");
        areaCollectiblesBtn.setVisibility(View.GONE);
        areaCollectiblesBtn.setOnClickListener(v -> {
            showAreaCollectibles = !showAreaCollectibles;
            updateAreaCollectiblesOverlay();
        });
        topLeftRow.addView(areaCollectiblesBtn, tlRowLp);

        LayoutParams mmLp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        mmLp.gravity = Gravity.TOP | Gravity.START;
        mmLp.topMargin = dp(8);
        mmLp.leftMargin = dp(8);
        mapFrame.addView(topLeftRow, mmLp);

        // Built-in floating SK & Heart Piece overlay on the In-Game Area Map (bottom-left)
        areaCollectiblesScroll = new ScrollView(ctx);
        areaCollectiblesScroll.setVerticalScrollBarEnabled(false);
        areaCollectiblesScroll.setBackground(roundRect(0xD80B0E14, STROKE_DIM, dp(10)));
        areaCollectiblesScroll.setPadding(dp(8), dp(6), dp(8), dp(6));
        areaCollectiblesScroll.setVisibility(View.GONE);
        areaCollectiblesList = new LinearLayout(ctx);
        areaCollectiblesList.setOrientation(LinearLayout.VERTICAL);
        areaCollectiblesScroll.addView(areaCollectiblesList);
        LayoutParams acLp = new LayoutParams(dp(220), dp(148));
        acLp.gravity = Gravity.BOTTOM | Gravity.START;
        acLp.leftMargin = dp(8);
        acLp.bottomMargin = dp(8);
        mapFrame.addView(areaCollectiblesScroll, acLp);

        timelineToggleBtn = pillText(ctx, ACCENT_GOLD, 0xDD0B0E14);
        timelineToggleBtn.setText("Adult Map \u21C4");
        timelineToggleBtn.setOnClickListener(v -> toggleTimeline());
        LayoutParams tlLp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        tlLp.gravity = Gravity.TOP | Gravity.END;
        tlLp.topMargin = dp(8);
        tlLp.rightMargin = dp(8);
        mapFrame.addView(timelineToggleBtn, tlLp);

        // One-thumb +, -, Fit zoom buttons in bottom-right of map
        LinearLayout zoomCol = new LinearLayout(ctx);
        zoomCol.setOrientation(LinearLayout.VERTICAL);
        TextView zIn = pillText(ctx, TEXT_MAIN, 0xDD141923);
        zIn.setText(" + ");
        zIn.setGravity(Gravity.CENTER);
        zIn.setOnClickListener(v -> mapView.zoomBy(1.45f));
        TextView zOut = pillText(ctx, TEXT_MAIN, 0xDD141923);
        zOut.setText(" \u2212 ");
        zOut.setGravity(Gravity.CENTER);
        zOut.setOnClickListener(v -> mapView.zoomBy(1f / 1.45f));
        TextView zFit = pillText(ctx, ACCENT_CYAN, 0xDD141923);
        zFit.setText("Fit");
        zFit.setGravity(Gravity.CENTER);
        zFit.setOnClickListener(v -> mapView.resetZoom());
        LinearLayout.LayoutParams zLp = new LinearLayout.LayoutParams(dp(38), dp(30));
        zLp.topMargin = dp(4);
        zoomCol.addView(zIn, zLp);
        zoomCol.addView(zOut, zLp);
        zoomCol.addView(zFit, zLp);
        LayoutParams zFrameLp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        zFrameLp.gravity = Gravity.BOTTOM | Gravity.END;
        zFrameLp.bottomMargin = dp(8);
        zFrameLp.rightMargin = dp(8);
        mapFrame.addView(zoomCol, zFrameLp);

        mapContainer.addView(mapFrame, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        LinearLayout regionCard = new LinearLayout(ctx);
        regionCard.setOrientation(LinearLayout.HORIZONTAL);
        regionCard.setGravity(Gravity.CENTER_VERTICAL);
        regionCard.setBackgroundColor(BG_CARD);
        regionCard.setPadding(dp(10), dp(6), dp(10), dp(6));

        LinearLayout regionTextCol = new LinearLayout(ctx);
        regionTextCol.setOrientation(LinearLayout.VERTICAL);
        regionTitle = new TextView(ctx);
        regionTitle.setTextColor(TEXT_MAIN);
        tsSp(regionTitle, 13);
        regionTitle.setTypeface(Typeface.DEFAULT_BOLD);
        regionTitle.setSingleLine(true);
        regionTitle.setEllipsize(TextUtils.TruncateAt.END);
        regionStats = new TextView(ctx);
        regionStats.setTextColor(TEXT_MUTED);
        tsSp(regionStats, 11);
        regionTextCol.addView(regionTitle);
        regionTextCol.addView(regionStats);
        regionCard.addView(regionTextCol, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        regionAreaBtn = pillText(ctx, ACCENT_CYAN, 0x2622D3EE);
        regionAreaBtn.setText("Area");
        regionAreaBtn.setOnClickListener(v -> {
            if (areaMapMode) stepAreaMap(1);
            else if (selectedRegionId != null) openAreaMapFor(selectedRegionId, false);
        });
        LinearLayout.LayoutParams btnLp = new LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        btnLp.leftMargin = dp(5);
        regionCard.addView(regionAreaBtn, btnLp);

        regionSkBtn = pillText(ctx, ACCENT_GOLD, 0x26F5C451);
        regionSkBtn.setText("SK");
        regionSkBtn.setOnClickListener(v -> {
            if (selectedRegionId != null) selectTab(TAB_SKULLTULAS);
        });
        regionCard.addView(regionSkBtn, btnLp);

        regionHpBtn = pillText(ctx, ACCENT_HEART, 0x26F05D74);
        regionHpBtn.setText("HP");
        regionHpBtn.setOnClickListener(v -> {
            if (selectedRegionId != null) selectTab(TAB_HEARTS);
        });
        regionCard.addView(regionHpBtn, btnLp);

        regionDoneBtn = pillText(ctx, ACCENT_DONE, 0x243FD48E);
        regionDoneBtn.setText("\u2713");
        regionDoneBtn.setOnClickListener(v -> toggleRegionComplete());
        regionCard.addView(regionDoneBtn, btnLp);

        mapContainer.addView(regionCard, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        content.addView(mapContainer, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        // 4b. Pure RomFS In-Game Area/Dungeon Map with Live SK/HP Pins (left) + Side Tracker (right)
        radarContainer = new LinearLayout(ctx);
        radarContainer.setOrientation(LinearLayout.VERTICAL);

        LinearLayout liveSplit = new LinearLayout(ctx);
        liveSplit.setOrientation(LinearLayout.HORIZONTAL);
        liveSplit.setPadding(dp(8), dp(6), dp(8), dp(6));

        FrameLayout liveMapSlot = new FrameLayout(ctx);
        radarView = new LiveRomfsMapView(ctx);
        liveMapSlot.addView(radarView, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        // Interactive Lost Woods Maze Navigator (shown instead of the generic 3x3 grid when in Lost Woods)
        lostWoodsCard = new LinearLayout(ctx);
        lostWoodsCard.setOrientation(LinearLayout.VERTICAL);
        lostWoodsCard.setBackground(roundRect(BG_CARD, STROKE_GOLD, dp(10)));
        lostWoodsCard.setPadding(dp(10), dp(8), dp(10), dp(8));
        lostWoodsCard.setVisibility(View.GONE);

        LinearLayout lwTop = new LinearLayout(ctx);
        lwTop.setOrientation(LinearLayout.HORIZONTAL);
        lwTop.setGravity(Gravity.CENTER_VERTICAL);
        TextView lwHdr = new TextView(ctx);
        lwHdr.setText("\uD83C\uDF3F Lost Woods Maze Guide");
        lwHdr.setTextColor(ACCENT_GOLD);
        tsSp(lwHdr, 12.5f);
        lwHdr.setTypeface(Typeface.DEFAULT_BOLD);
        lwTop.addView(lwHdr, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        lostWoodsHeadingBadge = pillText(ctx, ACCENT_CYAN, 0x2238D9F5);
        lostWoodsHeadingBadge.setText("From Kokiri Entrance");
        lwTop.addView(lostWoodsHeadingBadge);
        lostWoodsCard.addView(lwTop);

        LinearLayout lwActive = new LinearLayout(ctx);
        lwActive.setOrientation(LinearLayout.VERTICAL);
        lwActive.setBackground(roundRect(BG_CARD_ALT, STROKE_GOLD, dp(8)));
        lwActive.setPadding(dp(9), dp(7), dp(9), dp(7));
        LinearLayout.LayoutParams lwaLp = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        lwaLp.topMargin = dp(6);
        lwaLp.bottomMargin = dp(6);

        lostWoodsRouteTitle = new TextView(ctx);
        lostWoodsRouteTitle.setTextColor(TEXT_MAIN);
        tsSp(lostWoodsRouteTitle, 12);
        lostWoodsRouteTitle.setTypeface(Typeface.DEFAULT_BOLD);
        lwActive.addView(lostWoodsRouteTitle);

        HorizontalScrollView lwStepsScroll = new HorizontalScrollView(ctx);
        lwStepsScroll.setHorizontalScrollBarEnabled(false);
        lostWoodsStepsRow = new LinearLayout(ctx);
        lostWoodsStepsRow.setOrientation(LinearLayout.HORIZONTAL);
        lostWoodsStepsRow.setPadding(0, dp(5), 0, dp(4));
        lwStepsScroll.addView(lostWoodsStepsRow);
        lwActive.addView(lwStepsScroll);

        lostWoodsRouteTip = new TextView(ctx);
        lostWoodsRouteTip.setTextColor(TEXT_MUTED);
        tsSp(lostWoodsRouteTip, 10.5f);
        lwActive.addView(lostWoodsRouteTip);
        lostWoodsCard.addView(lwActive, lwaLp);

        ScrollView lwListScroll = new ScrollView(ctx);
        lwListScroll.setVerticalScrollBarEnabled(false);
        lostWoodsList = new LinearLayout(ctx);
        lostWoodsList.setOrientation(LinearLayout.VERTICAL);
        lwListScroll.addView(lostWoodsList);
        lostWoodsCard.addView(lwListScroll, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        liveMapSlot.addView(lostWoodsCard, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        LinearLayout.LayoutParams mvLp = new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1.35f);
        mvLp.rightMargin = dp(8);
        liveSplit.addView(liveMapSlot, mvLp);

        LinearLayout sideCard = new LinearLayout(ctx);
        sideCard.setOrientation(LinearLayout.VERTICAL);
        sideCard.setBackground(roundRect(BG_CARD, STROKE_GOLD, dp(10)));
        sideCard.setPadding(dp(8), dp(6), dp(8), dp(6));

        LinearLayout sideTop = new LinearLayout(ctx);
        sideTop.setOrientation(LinearLayout.HORIZONTAL);
        sideTop.setGravity(Gravity.CENTER_VERTICAL);
        liveSideHeader = new TextView(ctx);
        liveSideHeader.setTextColor(ACCENT_GOLD);
        tsSp(liveSideHeader, 11.5f);
        liveSideHeader.setTypeface(Typeface.DEFAULT_BOLD);
        liveSideHeader.setSingleLine(true);
        liveSideHeader.setEllipsize(TextUtils.TruncateAt.END);
        sideTop.addView(liveSideHeader, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        liveProgressPct = new TextView(ctx);
        liveProgressPct.setTextColor(ACCENT_DONE);
        tsSp(liveProgressPct, 10.5f);
        liveProgressPct.setTypeface(Typeface.DEFAULT_BOLD);
        sideTop.addView(liveProgressPct);
        sideCard.addView(sideTop);

        // Sleek per-area completion progress bar
        FrameLayout progTrack = new FrameLayout(ctx);
        progTrack.setBackground(roundRect(BG_CHIP, 0, dp(3)));
        liveProgressFill = new View(ctx);
        liveProgressFill.setBackground(roundRect(ACCENT_GOLD, 0, dp(3)));
        progTrack.addView(liveProgressFill, new LayoutParams(dp(1), LayoutParams.MATCH_PARENT));
        LinearLayout.LayoutParams progLp = new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(4));
        progLp.topMargin = dp(3);
        progLp.bottomMargin = dp(5);
        sideCard.addView(progTrack, progLp);

        // Smart era / type filter strip for live pins & side list
        HorizontalScrollView liveFilterScroll = new HorizontalScrollView(ctx);
        liveFilterScroll.setHorizontalScrollBarEnabled(false);
        liveFilterRow = new LinearLayout(ctx);
        liveFilterRow.setOrientation(LinearLayout.HORIZONTAL);
        liveFilterScroll.addView(liveFilterRow);
        LinearLayout.LayoutParams lfsLp = new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        lfsLp.bottomMargin = dp(4);
        sideCard.addView(liveFilterScroll, lfsLp);

        ScrollView sideScroll = new ScrollView(ctx);
        sideScroll.setVerticalScrollBarEnabled(false);
        liveSideList = new LinearLayout(ctx);
        liveSideList.setOrientation(LinearLayout.VERTICAL);
        sideScroll.addView(liveSideList);
        sideCard.addView(sideScroll, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        liveSplit.addView(sideCard, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1.0f));
        radarContainer.addView(liveSplit, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));

        // Tappable expandable full-hint card with requirement badge + optional TTS voice guidance
        hintDetailCard = new LinearLayout(ctx);
        hintDetailCard.setOrientation(LinearLayout.VERTICAL);
        hintDetailCard.setBackground(roundRect(0xF5121822, ACCENT_GOLD, dp(10)));
        hintDetailCard.setPadding(dp(12), dp(8), dp(12), dp(8));
        hintDetailCard.setVisibility(View.GONE);

        LinearLayout hdTop = new LinearLayout(ctx);
        hdTop.setOrientation(LinearLayout.HORIZONTAL);
        hdTop.setGravity(Gravity.CENTER_VERTICAL);
        hintDetailTitle = new TextView(ctx);
        hintDetailTitle.setTextColor(ACCENT_GOLD);
        tsSp(hintDetailTitle, 12.5f);
        hintDetailTitle.setTypeface(Typeface.DEFAULT_BOLD);
        hdTop.addView(hintDetailTitle, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        hintDetailSpeakBtn = pillText(ctx, ACCENT_CYAN, 0x2438D9F5);
        hintDetailSpeakBtn.setText("\uD83D\uDD0A");
        hintDetailSpeakBtn.setOnClickListener(v -> speakSelectedHint());
        hdTop.addView(hintDetailSpeakBtn, btnLp);

        hintDetailDoneBtn = pillText(ctx, ACCENT_DONE, 0x243FD48E);
        hintDetailDoneBtn.setText("\u2713 Found");
        hintDetailDoneBtn.setOnClickListener(v -> {
            if (selectedPinId != null) {
                toggleDone(selectedPinId);
                updateLivePinBar();
                rebuildLiveSidePanel(true);
                radarView.invalidate();
            }
        });
        hdTop.addView(hintDetailDoneBtn, btnLp);

        TextView hdClose = pillText(ctx, TEXT_MUTED, BG_CHIP);
        hdClose.setText("\u2715");
        hdClose.setOnClickListener(v -> {
            hintExpanded = false;
            hintDetailCard.setVisibility(View.GONE);
            stopSpeech();
        });
        hdTop.addView(hdClose, btnLp);
        hintDetailCard.addView(hdTop);

        hintDetailReq = new TextView(ctx);
        hintDetailReq.setTextColor(ACCENT_AMBER);
        tsSp(hintDetailReq, 10.5f);
        hintDetailReq.setTypeface(Typeface.DEFAULT_BOLD);
        hintDetailReq.setBackground(roundRect(0x22F59E0B, 0x55F59E0B, dp(6)));
        hintDetailReq.setPadding(dp(7), dp(2), dp(7), dp(2));
        hintDetailReq.setVisibility(View.GONE);
        LinearLayout.LayoutParams reqLp = new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        reqLp.topMargin = dp(4);
        hintDetailCard.addView(hintDetailReq, reqLp);

        ScrollView hdScroll = new ScrollView(ctx);
        hdScroll.setVerticalScrollBarEnabled(false);
        hintDetailBody = new TextView(ctx);
        hintDetailBody.setTextColor(TEXT_MAIN);
        tsSp(hintDetailBody, 11.5f);
        hintDetailBody.setPadding(0, dp(4), 0, dp(2));
        hdScroll.addView(hintDetailBody);
        hintDetailCard.addView(hdScroll, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(96)));

        LinearLayout.LayoutParams hdLp = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        hdLp.setMargins(dp(8), 0, dp(8), dp(4));
        radarContainer.addView(hintDetailCard, hdLp);

        LinearLayout radarBar = new LinearLayout(ctx);
        radarBar.setOrientation(LinearLayout.HORIZONTAL);
        radarBar.setGravity(Gravity.CENTER_VERTICAL);
        radarBar.setBackgroundColor(BG_CARD);
        radarBar.setPadding(dp(10), dp(6), dp(10), dp(6));

        radarInfo = new TextView(ctx);
        radarInfo.setTextColor(TEXT_MAIN);
        tsSp(radarInfo, 11.5f);
        radarInfo.setSingleLine(true);
        radarInfo.setEllipsize(TextUtils.TruncateAt.END);
        radarInfo.setOnClickListener(v -> {
            if (selectedPinId != null) {
                hintExpanded = !hintExpanded;
                updateLivePinBar();
            }
        });
        radarBar.addView(radarInfo, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        liveReturnBtn = pillText(ctx, BG_ROOT, ACCENT_CYAN);
        liveReturnBtn.setText("\u21A9 Live");
        liveReturnBtn.setVisibility(View.GONE);
        liveReturnBtn.setOnClickListener(v -> returnToLiveNav());
        radarBar.addView(liveReturnBtn, btnLp);

        lostWoodsToggleBtn = pillText(ctx, ACCENT_DONE, 0x243FD48E);
        lostWoodsToggleBtn.setText("\uD83D\uDDFA Map");
        lostWoodsToggleBtn.setVisibility(View.GONE);
        lostWoodsToggleBtn.setOnClickListener(v -> {
            showLostWoodsMaze = !showLostWoodsMaze;
            updateLostWoodsGuide();
        });
        radarBar.addView(lostWoodsToggleBtn, btnLp);

        livePinDoneBtn = pillText(ctx, ACCENT_DONE, 0x243FD48E);
        livePinDoneBtn.setText("\u2713 Found");
        livePinDoneBtn.setVisibility(View.GONE);
        livePinDoneBtn.setOnClickListener(v -> {
            if (selectedPinId != null) {
                toggleDone(selectedPinId);
                updateLivePinBar();
                rebuildLiveSidePanel(true);
                radarView.invalidate();
            }
        });
        radarBar.addView(livePinDoneBtn, btnLp);

        radarZoomBtn = pillText(ctx, ACCENT_GOLD, 0x26F5C451);
        radarZoomBtn.setText("Remaining");
        radarZoomBtn.setOnClickListener(v -> {
            liveShowAllPins = !liveShowAllPins;
            radarZoomBtn.setText(liveShowAllPins ? "All Items" : "Remaining");
            radarZoomBtn.setTextColor(liveShowAllPins ? ACCENT_CYAN : ACCENT_GOLD);
            rebuildLiveSidePanel(true);
            radarView.invalidate();
        });
        radarBar.addView(radarZoomBtn, btnLp);

        TextView recenterBtn = pillText(ctx, ACCENT_CYAN, 0x2038D9F5);
        recenterBtn.setText("\u2316");
        recenterBtn.setOnClickListener(v -> {
            if (livePosOk) {
                CompanionData.Region curR = CompanionData.regionById(activeLiveRegionId());
                float half = (curR != null ? curR.mapSpan : 300f) * 0.5f;
                areaMinX = liveX - half; areaMaxX = liveX + half;
                areaMinZ = liveZ - half; areaMaxZ = liveZ + half;
                areaBoundsInit = true;
                radarView.invalidate();
            }
        });
        radarBar.addView(recenterBtn, btnLp);

        TextView prevAreaBtn = pillText(ctx, TEXT_MAIN, BG_CHIP);
        prevAreaBtn.setText("\u25C0");
        prevAreaBtn.setOnClickListener(v -> {
            stepAreaMap(-1);
            selectedPinId = null;
            updateLivePinBar();
            rebuildLiveSidePanel(true);
        });
        radarBar.addView(prevAreaBtn, btnLp);

        TextView nextAreaBtn = pillText(ctx, TEXT_MAIN, BG_CHIP);
        nextAreaBtn.setText("\u25B6");
        nextAreaBtn.setOnClickListener(v -> {
            stepAreaMap(1);
            selectedPinId = null;
            updateLivePinBar();
            rebuildLiveSidePanel(true);
        });
        radarBar.addView(nextAreaBtn, btnLp);

        radarContainer.addView(radarBar, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        content.addView(radarContainer, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        // 4c. Checklist ScrollView
        listScroll = new ScrollView(ctx);
        listContainer = new LinearLayout(ctx);
        listContainer.setOrientation(LinearLayout.VERTICAL);
        listContainer.setPadding(dp(10), dp(4), dp(10), dp(16));
        listScroll.addView(listContainer, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        content.addView(listScroll, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        // 4d. Alpine Notes Dashboard (Stats, Milestones, Ocarina Songbook, Quick Area Reminders)
        notesScroll = new ScrollView(ctx);
        notesContainer = new LinearLayout(ctx);
        notesContainer.setOrientation(LinearLayout.VERTICAL);
        notesContainer.setPadding(dp(10), dp(6), dp(10), dp(18));
        notesScroll.addView(notesContainer, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        content.addView(notesScroll, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        // 5. Pure black OLED dim overlay
        dimOverlay = new TextView(ctx);
        dimOverlay.setBackgroundColor(Color.BLACK);
        dimOverlay.setTextColor(0xFF282E3A);
        tsSp(dimOverlay, 13);
        dimOverlay.setGravity(Gravity.CENTER);
        dimOverlay.setText("OLED dimmed \u2022 Tap to wake companion");
        dimOverlay.setVisibility(View.GONE);
        dimOverlay.setOnClickListener(v -> setDimmed(false));
        addView(dimOverlay, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        updateCounters();
        updateRegionCard();
        selectTab(TAB_RADAR);
        art = OotArt.ready;
        buildShell(ctx);
        showPage(PAGE_MAP);
    }

    // ---- the game's own look (build 775) ----
    private OotArt art;                 // the player's own copy's letters and pictures; null until they are read, or for good when they can't be
    private boolean artAsked; private int artMisses; private long artLast;

    private void askArt() {
        long now = android.os.SystemClock.uptimeMillis(); if (art != null || artAsked || artMisses > 40 || now - artLast < 2000) return; artAsked = true; artLast = now; Context c = getContext().getApplicationContext();
        Thread t = new Thread(() -> {
            OotArt a = null; try { a = OotArt.load(c); } catch (Throwable e) { android.util.Log.w("nxnative", "Ocarina's look: " + e); }
            OotArt g = a; post(() -> { artAsked = false; if (g == null) artMisses++; else { OotArt.ready = g; putOn(g); } });
        }, "oot look"); t.setPriority(Thread.MIN_PRIORITY); t.start();
    }
    /** The screen again with the game's own pieces, on the page it was on */
    private void putOn(OotArt a) { art = a; int p = page; removeView(shell); textBase.clear(); buildShell(getContext()); showPage(p); areaMapPath = null; loadAreaMapAsync(); }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        removeCallbacks(poller);
        post(poller);
        if (selectedRegionId == null) selectedRegionId = "field";
        loadAreaMapAsync();
    }

    @Override protected void onDetachedFromWindow() {
        removeCallbacks(poller);
        keepFog();
        if (tts != null) {
            try { tts.stop(); tts.shutdown(); } catch (Throwable ignored) {}
            tts = null;
            ttsReady = false;
        }
        super.onDetachedFromWindow();
    }

    private void pollTelemetry() {
        String raw = "";
        try {
            String s = Native.ootTelemetry();
            if (s != null) raw = s;
        } catch (Throwable ignored) {}

        boolean gotLive = false;
        String areaFromRam = "";
        String mapFromRam = "";
        boolean posOk = false;
        float px = liveX, py = liveY, pz = liveZ, pyaw = liveYaw;
        boolean uvOk = false;
        float pu = liveU, pv = liveV, puvYaw = liveUvYaw;

        if (!raw.isEmpty()) {
            for (String tok : raw.split(" ")) {
                int eq = tok.indexOf('=');
                if (eq <= 0) continue;
                String k = tok.substring(0, eq);
                String v = tok.substring(eq + 1);
                try {
                    switch (k) {
                        case "ok": gotLive = "1".equals(v); break;
                        case "rupees": liveRupees = Integer.parseInt(v); break;
                        case "life": liveLife = Integer.parseInt(v); break;
                        case "max_life": liveMaxLife = Integer.parseInt(v); break;
                        case "magic": liveMagic = Integer.parseInt(v); break;
                        case "max_magic": liveMaxMagic = Integer.parseInt(v); break;
                        case "sk": liveSk = Integer.parseInt(v); break;
                        case "arr": liveArr = Integer.parseInt(v); break;
                        case "bmb": liveBmb = Integer.parseInt(v); break;
                        case "chu": liveChu = Integer.parseInt(v); break;
                        case "nut": liveNut = Integer.parseInt(v); break;
                        case "sed": liveSed = Integer.parseInt(v); break;
                        case "stk": liveStk = Integer.parseInt(v); break;
                        case "bean": liveBean = Integer.parseInt(v); break;
                        case "pos_ok": posOk = "1".equals(v); break;
                        case "x": px = Float.parseFloat(v); break;
                        case "y": py = Float.parseFloat(v); break;
                        case "z": pz = Float.parseFloat(v); break;
                        case "yaw": pyaw = Float.parseFloat(v); break;
                        case "uv_ok": uvOk = "1".equals(v); break;
                        case "u": pu = Float.parseFloat(v); break;
                        case "v": pv = Float.parseFloat(v); break;
                        case "uv_yaw": puvYaw = Float.parseFloat(v); break;
                        case "area": areaFromRam = v; break;
                        case "map": mapFromRam = v; break;
                    }
                } catch (NumberFormatException ignored) {}
            }
        }

        liveOk = gotLive;
        livePosOk = posOk;
        liveUvOk = uvOk;
        boolean mapVariantChanged = false;
        if (!mapFromRam.isEmpty()) {
            String mapRid = CompanionData.matchRegionId(mapFromRam);
            if (mapRid != null) {
                String prevMap = liveMapByRegion.get(mapRid);
                if (!mapFromRam.equals(prevMap)) {
                    liveMapByRegion.put(mapRid, mapFromRam);
                    if (mapRid.equals(liveRegionId)) mapVariantChanged = true;
                }
            }
        }

        // Fallback to newest caption.sav every 3s if RAM area string is empty
        String area = areaFromRam;
        long now = System.currentTimeMillis();
        if (area.isEmpty() && now - lastCaptionCheckMs >= 3000L) {
            lastCaptionCheckMs = now;
            String cap = readLatestCaptionArea();
            if (!cap.isEmpty()) area = cap;
        }
        if (!area.isEmpty() && !area.equals(liveAreaRaw)) {
            liveAreaRaw = area;
            String prevRegion = liveRegionId;
            liveRegionId = CompanionData.matchRegionId(area);
            try { Native.note("[companion] area " + area + " -> " + (liveRegionId != null ? liveRegionId : "no map")); } catch (Throwable ignored) {}
            CompanionData.Region lr = CompanionData.regionById(liveRegionId);
            if (area.endsWith("_Child") || area.contains("Child")) setLiveEra(false);
            else if (area.endsWith("_Adult") || area.contains("Adult")) setLiveEra(true);
            else if (lr != null && lr.worldEra == CompanionData.ERA_CHILD) setLiveEra(false);
            else if (lr != null && lr.worldEra == CompanionData.ERA_ADULT) setLiveEra(true);
            trailCount = 0; // reset local trail when entering or warping to a new area
            uvTrailCount = 0;
            areaBoundsInit = false;
            drawPosInit = false;
            drawUvInit = false;
            // Whenever the player actually moves or warps into a new area, automatically follow them live!
            if (liveRegionId != null && (!liveRegionId.equals(prevRegion) || selectedRegionId == null || followLiveArea)) {
                followLiveArea = true;
                liveFollowBtn.setText("Live \u25CF");
                liveFollowBtn.setTextColor(ACCENT_CYAN);
                selectedRegionId = liveRegionId;
                selectedPinId = null;
                updateRegionCard();
                loadAreaMapAsync();
                rebuildLiveSidePanel(true);
                updateLivePinBar();
                if (areaMapMode) {
                    openAreaMapFor(liveRegionId, true);
                }
            }
        } else if (mapVariantChanged && followLiveArea && liveRegionId != null && liveRegionId.equals(selectedRegionId)) {
            loadAreaMapAsync();
        }

        if (posOk) {
            CompanionData.Region curR = CompanionData.regionById(liveRegionId);
            float calibratedHalf = (curR != null ? curR.mapSpan : 300f) * 0.5f;
            if (!areaBoundsInit) {
                areaBoundsInit = true;
                areaMinX = px - calibratedHalf; areaMaxX = px + calibratedHalf;
                areaMinZ = pz - calibratedHalf; areaMaxZ = pz + calibratedHalf;
            } else if (Math.hypot(px - liveX, pz - liveZ) < 40f) {
                // Only expand calibrated area bounds during smooth walking/riding; never let a warp/glitch blow out map scale
                float pad = Math.max(12f, calibratedHalf * 0.08f);
                if (px < areaMinX) areaMinX = px - pad;
                if (px > areaMaxX) areaMaxX = px + pad;
                if (pz < areaMinZ) areaMinZ = pz - pad;
                if (pz > areaMaxZ) areaMaxZ = pz + pad;
            }
            // If player moved > 1.0 unit (and < 250 units teleport), append to breadcrumb trail
            if (trailCount == 0) {
                trailX[0] = px; trailZ[0] = pz; trailCount = 1;
            } else {
                float dx = px - trailX[trailCount - 1];
                float dz = pz - trailZ[trailCount - 1];
                float d2 = dx * dx + dz * dz;
                if (d2 > 250f * 250f) {
                    trailCount = 1;
                    trailX[0] = px; trailZ[0] = pz;
                } else if (d2 >= 1.0f) {
                    if (trailCount == MAX_TRAIL) {
                        System.arraycopy(trailX, 1, trailX, 0, MAX_TRAIL - 1);
                        System.arraycopy(trailZ, 1, trailZ, 0, MAX_TRAIL - 1);
                        trailCount = MAX_TRAIL - 1;
                    }
                    trailX[trailCount] = px;
                    trailZ[trailCount] = pz;
                    trailCount++;
                }
            }
            liveX = px; liveY = py; liveZ = pz; liveYaw = pyaw;
            if (!hasLastDist) {
                lastDistX = px; lastDistZ = pz; hasLastDist = true;
            } else {
                float dd = (float) Math.hypot(px - lastDistX, pz - lastDistZ);
                if (dd >= 0.25f && dd <= 15f) {
                    sessionDistM += dd;
                    lastDistX = px; lastDistZ = pz;
                } else if (dd > 15f) {
                    lastDistX = px; lastDistZ = pz;
                }
            }
            if (!drawPosInit) {
                drawX = px; drawZ = pz; drawYaw = pyaw;
                drawPosInit = true;
            } else {
                drawX += (px - drawX) * 0.42f;
                drawZ += (pz - drawZ) * 0.42f;
                float dYaw = pyaw - drawYaw;
                while (dYaw > (float) Math.PI) dYaw -= (float) (2.0 * Math.PI);
                while (dYaw < (float) -Math.PI) dYaw += (float) (2.0 * Math.PI);
                drawYaw += dYaw * 0.45f;
            }
        }

        if (uvOk) {
            liveU = pu; liveV = pv; liveUvYaw = puvYaw;
            if (!drawUvInit || Math.hypot(pu - drawU, pv - drawV) > 0.12f) {
                // Snap immediately on load/warp so pointer NEVER lags at an old or arbitrary point!
                drawU = pu; drawV = pv; drawUvYaw = puvYaw;
                drawUvInit = true;
                uvTrailCount = 1;
                uvTrailU[0] = pu; uvTrailV[0] = pv;
            } else {
                drawU += (pu - drawU) * 0.55f;
                drawV += (pv - drawV) * 0.55f;
                float dYaw = puvYaw - drawUvYaw;
                while (dYaw > (float) Math.PI) dYaw -= (float) (2.0 * Math.PI);
                while (dYaw < (float) -Math.PI) dYaw += (float) (2.0 * Math.PI);
                drawUvYaw += dYaw * 0.55f;
                if (uvTrailCount == 0) {
                    uvTrailU[0] = pu; uvTrailV[0] = pv; uvTrailCount = 1;
                } else {
                    float du = pu - uvTrailU[uvTrailCount - 1];
                    float dv = pv - uvTrailV[uvTrailCount - 1];
                    if (du * du + dv * dv >= 0.004f * 0.004f) {
                        if (uvTrailCount == MAX_TRAIL) {
                            System.arraycopy(uvTrailU, 1, uvTrailU, 0, MAX_TRAIL - 1);
                            System.arraycopy(uvTrailV, 1, uvTrailV, 0, MAX_TRAIL - 1);
                            uvTrailCount = MAX_TRAIL - 1;
                        }
                        uvTrailU[uvTrailCount] = pu;
                        uvTrailV[uvTrailCount] = pv;
                        uvTrailCount++;
                    }
                }
            }
        }

        if (gotLive) askArt();
        trackGuide(android.os.SystemClock.uptimeMillis());
        updateLiveUi();
        refreshRomfsPinsAsync(false);
    }

    // ---- what the player has reached (build 763) ----
    private static final long STOOD_MS = 8000L;          // this long in an area with the minimap up; a scene set elsewhere shows none
    private static final long STOOD_NO_MAP_MS = 45000L;  // the same without the minimap's place
    private String stoodAt = "";
    private long stoodSince, stoodPlayed, stoodLast, fogKept;
    private boolean liveAdult;
    private final java.util.HashMap<String, OotGuide.Fog> fogs = new java.util.HashMap<>();   // by area and floor, each kept under its own name (one for all floors until build 775)

    private void keepGuide() { prefs.edit().putString(titleKey + "guide", guide.save()).apply(); }

    private void setLiveEra(boolean adult) {
        liveAdult = adult; setAdultTimeline(adult);
        if (prefs.getBoolean(titleKey + "era_adult", false) != adult) prefs.edit().putBoolean(titleKey + "era_adult", adult).apply();
    }

    private void trackGuide(long now) {
        guide.now(liveOk ? liveRegionId : null, liveAdult);
        if (!liveOk || liveRegionId == null) { stoodAt = ""; return; }
        int v = guide.version; boolean keep = guide.bags(liveBmb, liveArr, liveSed, liveBean);
        String at = liveRegionId + (liveAdult ? "/a" : "/c");
        if (!at.equals(stoodAt)) { stoodAt = at; stoodSince = now; stoodPlayed = 0; } else if (liveUvOk) stoodPlayed += Math.min(1000L, now - stoodLast);
        stoodLast = now;
        if (stoodPlayed >= STOOD_MS || now - stoodSince >= STOOD_NO_MAP_MS) keep |= guide.stoodIn(liveRegionId, liveAdult);
        if (keep) { keepGuide(); if (guide.version != v) radarView.invalidate(); }
        walkFog(now);
    }

    private boolean fogged(String rid) { CompanionData.Region r = CompanionData.regionById(rid); return r != null && r.dungeon && r.romfsMap(true) != null && !guide.mapWhole(rid); }

    private OotGuide.Fog fogFor(String rid, int floor) {
        String k = mapFloorCount > 1 && floor >= 0 ? rid + "@" + floorLabel(floor) : rid; OotGuide.Fog f = fogs.get(k);
        if (f == null) { f = OotGuide.Fog.of(prefs.getString(titleKey + "fog_" + k, prefs.getString(titleKey + "fog_" + rid, ""))); fogs.put(k, f); }
        return f;
    }
    private void keepFog() { for (java.util.Map.Entry<String, OotGuide.Fog> e : fogs.entrySet()) if (e.getValue().dirty) { e.getValue().dirty = false; prefs.edit().putString(titleKey + "fog_" + e.getKey(), e.getValue().save()).apply(); } }

    // ---- a dungeon's floors (build 775) ----
    private Bitmap floorMain, floorBack; private String floorAt = "";   // the floor on screen: its rooms as the game draws them, and the shape of all of them
    /** The floor the map shows: the one picked, else the one Link is on, else the ground floor */
    private int shownFloor(String rid) {
        if (mapFloorCount <= 1) return 0; if (selectedFloorFilter >= 0) return Math.min(selectedFloorFilter, mapFloorCount - 1);
        int f = rid != null && rid.equals(liveRegionId) ? estimateLiveFloor() : -1; return f >= 0 ? f : Math.max(0, Math.min(mapBaseFloor, mapFloorCount - 1));
    }
    /** Reads the shown floor's pictures when another floor, water level or state of it is wanted. ("..._All", which the map showed alone until build 775, is a dungeon's shadow: black inside) */
    private void wantFloor() {
        String rid = activeLiveRegionId(); CompanionData.Region r = CompanionData.regionById(rid); String base = r == null || !r.dungeon ? null : OotMaps.dungeon(r.romfsMap(adultTimeline)), banc = base == null ? null : regionToRomfsBanc(rid, adultTimeline);
        if (base == null) { floorMain = floorBack = null; floorAt = ""; return; }
        if (banc == null || !banc.equals(romfsPinsBanc)) return;
        String floor = mapFloorCount < 1 ? "1F" : floorLabel(shownFloor(rid)), seen = liveMapByRegion.get(rid), key = base + "|" + floor + "|" + OotMaps.variant(base, floor, seen); if (key.equals(floorAt)) return; floorAt = key; Context c = getContext().getApplicationContext();
        mapExec.execute(() -> {
            Bitmap main = floorPicture(c, OotMaps.floor(base, floor, seen, "Main"), 1400), back = floorPicture(c, OotMaps.floor(base, floor, seen, "Back"), 700);
            post(() -> { if (!key.equals(floorAt)) return; floorMain = main; floorBack = back; radarView.invalidate(); });
        });
    }
    private static Bitmap floorPicture(Context c, java.util.List<String> paths, int max) { for (String p : paths) if (Native.gameFile(p, 0, null) > 0) return AstcDecoder.sheet(c, p, max); return null; }

    /** A dungeon's map opens where Link walks (by the map's own projection). */
    private void walkFog(long now) {
        CompanionData.Region r = CompanionData.regionById(liveRegionId); if (r == null || !r.dungeon || !livePosOk || !mapProjOk) return;
        String banc = regionToRomfsBanc(liveRegionId, adultTimeline); if (banc == null || !banc.equals(romfsPinsBanc)) return;
        OotGuide.Fog fog = fogFor(liveRegionId, mapFloorCount > 1 ? estimateLiveFloor() : 0);
        boolean n = fog.walk(0.5f + (liveX - mapProjCx) / mapProjW, 0.5f + (liveZ - mapProjCz) / mapProjH, Math.max(0.05f, Math.min(0.16f, 32f / mapProjW)), mapProjW / mapProjH);
        if (n) radarView.invalidate();
        if (fog.dirty && now - fogKept > 5000L) { fogKept = now; keepFog(); }
    }

    private void setGuideLevel(int level) {
        if (guide.level == level) return;
        guide.level = level; guide.version++; keepGuide();
        if (level != OotGuide.FULL) { if (!guide.adult()) setAdultTimeline(false); showLostWoodsMaze = false; selectedRomfsPin = null; selectedFloorFilter = -1; }
        else showLostWoodsMaze = true;
        radarView.invalidate(); refreshShell(true);
    }

    /** Recursively finds the most recently modified slot_XX/caption.sav under the title's save folder. */
    private File findNewestCaption(File dir, int depth, File best) {
        if (dir == null || !dir.isDirectory() || depth > 4) return best;
        File[] list = dir.listFiles();
        if (list == null) return best;
        for (File f : list) {
            if (f.isFile() && "caption.sav".equals(f.getName())) {
                if (best == null || f.lastModified() > best.lastModified()) best = f;
            } else if (f.isDirectory()) {
                best = findNewestCaption(f, depth + 1, best);
            }
        }
        return best;
    }

    private String readLatestCaptionArea() {
        try {
            File newest = findNewestCaption(AppStorage.save(getContext(), titleId), 0, null);
            if (newest == null) newest = findNewestCaption(new File(AppStorage.root(getContext()), "saves"), 0, null);
            if (newest == null || newest.length() < 0x30 || newest.length() > 131072) return "";
            byte[] data = new byte[(int) newest.length()];
            try (FileInputStream in = new FileInputStream(newest)) {
                int got = 0;
                while (got < data.length) {
                    int r = in.read(data, got, data.length - got);
                    if (r <= 0) break;
                    got += r;
                }
            }
            ByteBuffer bb = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN);
            if (bb.getInt(0) != 0x01020304) return "";
            int tblEnd = bb.getInt(8);
            if (tblEnd <= 0x28 || tblEnd >= data.length) return "";
            String best = "";
            for (int off = 0x28; off + 8 <= tblEnd; off += 8) {
                int h = bb.getInt(off);
                int v = bb.getInt(off + 4);
                if (h == 0x0cccc6cd || h == 0xf74e0e8e) {
                    if (v >= tblEnd && v < data.length) {
                        int end = v;
                        while (end < data.length && end < v + 96 && data[end] != 0) end++;
                        if (end > v) {
                            String s = new String(data, v, end - v);
                            if (h == 0x0cccc6cd) return s;
                            best = s;
                        }
                    }
                }
            }
            return best;
        } catch (Throwable ignored) {
            return "";
        }
    }

    private void updateLiveUi() {
        if (liveOk) {
            syncBadge.setText("\u25CF LIVE");
            syncBadge.setTextColor(ACCENT_DONE);
            syncBadge.setBackground(roundRect(0x243FD48E, 0, dp(12)));
            rupeeBadge.setText("\u25C6 " + liveRupees);
            rupeeBadge.setVisibility(View.VISIBLE);
        } else {
            syncBadge.setText("\u25CB SYNC");
            syncBadge.setTextColor(TEXT_MUTED);
            syncBadge.setBackground(roundRect(BG_CHIP, 0, dp(12)));
            rupeeBadge.setVisibility(View.GONE);
        }

        updateCounters();

        StringBuilder sb = new StringBuilder();
        if (!liveAreaRaw.isEmpty()) {
            sb.append(CompanionData.formatAreaLabel(liveAreaRaw));
        }
        if (liveOk) {
            if (sb.length() > 0) sb.append("  \u2022  ");
            sb.append("Arr ").append(liveArr)
              .append("  Bmb ").append(liveBmb)
              .append("  Chu ").append(liveChu)
              .append("  Nut ").append(liveNut)
              .append("  Sed ").append(liveSed)
              .append("  Stk ").append(liveStk)
              .append("  Bean ").append(liveBean);
        }
        if (sb.length() > 0 && activeTab != TAB_MAP && activeTab != TAB_RADAR) {
            liveStrip.setText(sb.toString());
            liveStrip.setVisibility(View.VISIBLE);
        } else {
            liveStrip.setVisibility(View.GONE);
        }

        // The map tabs poll at ~16 Hz, but redrawing the whole map (and the pin bar) every poll kept the UI's RenderThread busy on a phone whose GPU and CPU are
        // the game's: redraw when Link moved or turned, and otherwise every 4th poll (~4 Hz) for the pins' pulse
        boolean moved = Math.abs(liveU - drawnU) > 0.0005f || Math.abs(liveV - drawnV) > 0.0005f || Math.abs(liveUvYaw - drawnYaw) > 0.02f;
        boolean redraw = moved || (++idlePolls & 3) == 0;
        if (redraw) { pulseTick = (pulseTick + 1) % 12; drawnU = liveU; drawnV = liveV; drawnYaw = liveUvYaw; }
        if (activeTab == TAB_MAP && redraw) mapView.invalidate();
        if (activeTab == TAB_RADAR) {
            rebuildLiveSidePanel(false);
            if (redraw) {
                updateLivePinBar();
                updateLostWoodsGuide();
                radarView.invalidate();
            }
        }
        if (activeTab == TAB_NOTES) {
            long nowMs = System.currentTimeMillis();
            if (nowMs - lastNotesRefreshMs >= 2000L) {
                lastNotesRefreshMs = nowMs;
                rebuildNotesTab();
            }
        }
        refreshShell(false);
    }

    private String guidanceText(CompanionData.Item it) {
        if (it == null) return "";
        return fullGuideMode ? CompanionData.hintWithoutRequires(it) : CompanionData.shortHint(it);
    }

    private void toggleGuideMode() {
        fullGuideMode = !fullGuideMode;
        prefs.edit().putBoolean("guide_full_mode", fullGuideMode).apply();
        guideToggleBtn.setText(fullGuideMode ? "\uD83D\uDCD6 Full Guide" : "\uD83D\uDCA1 Hints");
        guideToggleBtn.setTextColor(fullGuideMode ? ACCENT_GOLD : ACCENT_CYAN);
        guideToggleBtn.setBackground(roundRect(fullGuideMode ? 0x28E5BD57 : 0x2438D9F5, 0, dp(12)));
        updateLivePinBar();
        if (activeTab == TAB_SKULLTULAS || activeTab == TAB_HEARTS) rebuildList();
        if (activeTab == TAB_NOTES) rebuildNotesTab();
    }

    private void speakSelectedHint() {
        CompanionData.Item pin = itemById(selectedPinId);
        if (pin == null) return;
        String text = pin.title + ". " + guidanceText(pin);
        if (tts == null) {
            pendingSpeech = text;
            try {
                tts = new TextToSpeech(getContext().getApplicationContext(), status -> {
                    if (status == TextToSpeech.SUCCESS && tts != null) {
                        tts.setLanguage(Locale.US);
                        ttsReady = true;
                        if (pendingSpeech != null) {
                            tts.speak(pendingSpeech, TextToSpeech.QUEUE_FLUSH, null, "alpine_hint");
                            pendingSpeech = null;
                        }
                    }
                });
            } catch (Throwable ignored) {
                tts = null;
            }
        } else if (ttsReady) {
            try { tts.speak(text, TextToSpeech.QUEUE_FLUSH, null, "alpine_hint"); } catch (Throwable ignored) {}
        }
    }

    private void stopSpeech() {
        pendingSpeech = null;
        if (tts != null) {
            try { tts.stop(); } catch (Throwable ignored) {}
        }
    }

    private boolean matchesLiveFilter(CompanionData.Item it) {
        if (it == null) return false;
        if (liveKindFilter == CompanionData.KIND_SKULLTULA && it.kind != CompanionData.KIND_SKULLTULA) return false;
        if (liveKindFilter == CompanionData.KIND_HEART && it.kind != CompanionData.KIND_HEART) return false;
        if (liveKindFilter == CompanionData.KIND_UPGRADE && it.kind != CompanionData.KIND_UPGRADE) return false;
        if (liveNightOnly && !it.nightOnly) return false;
        if (liveEraOnly) {
            int wantEra = adultTimeline ? CompanionData.ERA_ADULT : CompanionData.ERA_CHILD;
            if ((it.era & wantEra) == 0) return false;
        }
        return true;
    }

    private void rebuildLiveFilterRow() {
        liveFilterRow.removeAllViews();
        Context ctx = getContext();
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        lp.rightMargin = dp(4);

        TextView eraBtn = miniFilterChip(ctx, liveEraOnly ? (adultTimeline ? "Adult" : "Child") : "Era:All", liveEraOnly, ACCENT_DONE);
        eraBtn.setOnClickListener(v -> {
            liveEraOnly = !liveEraOnly;
            rebuildLiveSidePanel(true);
            radarView.invalidate();
        });
        liveFilterRow.addView(eraBtn, lp);

        TextView skBtn = miniFilterChip(ctx, "SK", liveKindFilter == CompanionData.KIND_SKULLTULA, ACCENT_GOLD);
        skBtn.setOnClickListener(v -> {
            liveKindFilter = (liveKindFilter == CompanionData.KIND_SKULLTULA) ? -1 : CompanionData.KIND_SKULLTULA;
            rebuildLiveSidePanel(true);
            radarView.invalidate();
        });
        liveFilterRow.addView(skBtn, lp);

        TextView hpBtn = miniFilterChip(ctx, "\u2665", liveKindFilter == CompanionData.KIND_HEART, ACCENT_HEART);
        hpBtn.setOnClickListener(v -> {
            liveKindFilter = (liveKindFilter == CompanionData.KIND_HEART) ? -1 : CompanionData.KIND_HEART;
            rebuildLiveSidePanel(true);
            radarView.invalidate();
        });
        liveFilterRow.addView(hpBtn, lp);

        TextView upgBtn = miniFilterChip(ctx, "\u2605", liveKindFilter == CompanionData.KIND_UPGRADE, ACCENT_UPG);
        upgBtn.setOnClickListener(v -> {
            liveKindFilter = (liveKindFilter == CompanionData.KIND_UPGRADE) ? -1 : CompanionData.KIND_UPGRADE;
            rebuildLiveSidePanel(true);
            radarView.invalidate();
        });
        liveFilterRow.addView(upgBtn, lp);

        TextView nightBtn = miniFilterChip(ctx, "\u263D", liveNightOnly, ACCENT_AMBER);
        nightBtn.setOnClickListener(v -> {
            liveNightOnly = !liveNightOnly;
            rebuildLiveSidePanel(true);
            radarView.invalidate();
        });
        liveFilterRow.addView(nightBtn, lp);
    }

    private TextView miniFilterChip(Context ctx, String label, boolean on, int accent) {
        TextView tv = new TextView(ctx);
        tv.setText(label);
        tsSp(tv, 9.5f);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setTextColor(on ? BG_ROOT : TEXT_MUTED);
        tv.setPadding(dp(7), dp(3), dp(7), dp(3));
        tv.setBackground(roundRect(on ? accent : BG_CHIP, on ? 0 : STROKE_DIM, dp(10)));
        return tv;
    }

    private CompanionData.Item itemById(String id) {
        if (id == null) return null;
        for (CompanionData.Item it : CompanionData.SKULLTULAS) if (it.id.equals(id)) return it;
        for (CompanionData.Item it : CompanionData.HEART_PIECES) if (it.id.equals(id)) return it;
        for (CompanionData.Item it : CompanionData.UPGRADES) if (it.id.equals(id)) return it;
        for (CompanionData.Item it : CompanionData.BEANS) if (it.id.equals(id)) return it;
        return null;
    }

    private void updateLivePinBar() {
        CompanionData.Item pin = itemById(selectedPinId);
        if (pin != null) {
            String ic = (pin.kind == CompanionData.KIND_SKULLTULA) ? "\uD83D\uDD77 "
                    : (pin.kind == CompanionData.KIND_HEART ? "\u2665 " : pin.kind == CompanionData.KIND_BEAN ? "\u2618 " : "\u2605 ");
            String era = pin.era == CompanionData.ERA_CHILD ? " [Child]"
                    : (pin.era == CompanionData.ERA_ADULT ? " [Adult]" : "");
            String night = pin.nightOnly ? " \u263D Night" : "";
            String modeTag = fullGuideMode ? " [Full]" : " [Hint]";
            radarInfo.setText(ic + pin.title + (hintExpanded ? " \u25BE" : " \u25B4 Tap for " + (fullGuideMode ? "guide" : "hint")));
            boolean done = isDone(pin.id);
            livePinDoneBtn.setText(done ? "Undo" : "\u2713 Found");
            livePinDoneBtn.setTextColor(done ? TEXT_MUTED : ACCENT_DONE);
            livePinDoneBtn.setVisibility(View.VISIBLE);

            if (hintExpanded) {
                hintDetailTitle.setText(ic + pin.title + era + night + modeTag);
                hintDetailTitle.setTextColor(pin.kind == CompanionData.KIND_SKULLTULA ? ACCENT_GOLD
                        : (pin.kind == CompanionData.KIND_HEART ? ACCENT_HEART : pin.kind == CompanionData.KIND_BEAN ? ACCENT_BEAN : ACCENT_UPG));
                String req = CompanionData.extractRequires(pin);
                if (!req.isEmpty()) {
                    hintDetailReq.setText("Requires: " + req);
                    hintDetailReq.setVisibility(View.VISIBLE);
                } else {
                    hintDetailReq.setVisibility(View.GONE);
                }
                hintDetailBody.setText(guidanceText(pin));
                hintDetailDoneBtn.setText(done ? "Undo" : "\u2713 Mark Found");
                hintDetailDoneBtn.setTextColor(done ? TEXT_MUTED : ACCENT_DONE);
                hintDetailCard.setVisibility(View.VISIBLE);
            } else {
                hintDetailCard.setVisibility(View.GONE);
            }
        } else {
            hintExpanded = false;
            hintDetailCard.setVisibility(View.GONE);
            String rid = activeLiveRegionId();
            CompanionData.Region r = CompanionData.regionById(rid);
            String nm = r != null ? r.name : "Hyrule";
            radarInfo.setText("\u25CF " + nm + "  \u2022  Tap \uD83D\uDD77 / \u2665 / \u2605 on right");
            livePinDoneBtn.setVisibility(View.GONE);
        }
        String activeRid = activeLiveRegionId();
        boolean awayFromLive = liveRegionId != null && (!followLiveArea || !liveRegionId.equals(activeRid));
        if (awayFromLive) {
            CompanionData.Region lr = CompanionData.regionById(liveRegionId);
            liveReturnBtn.setText("\u21A9 " + (lr != null ? lr.shortLabel : "Live"));
            liveReturnBtn.setVisibility(View.VISIBLE);
        } else {
            liveReturnBtn.setVisibility(View.GONE);
        }
    }

    private static final String[][] LOST_WOODS_ROUTES = {
        {"\uD83C\uDF3F Sacred Grove (Saria / Forest Temple)", "R,L,R,L,F,L,R", "Follow Saria's Song music; defeat Wolfos at the northern gate."},
        {"\uD83D\uDD25 Goron City Shortcut",                 "R,L",           "Blast the boulders inside the alcove to open the Goron City warp."},
        {"\uD83D\uDCA7 Zora River Shortcut",                 "R,L,R",         "Dive into the underwater tunnel (requires Silver Scale)."},
        {"\uD83C\uDFAD Forest Stage (Stick / Nut Upgrades)", "R,L,R,L,L",     "Drop into the hidden grotto near the butterflies (Skull Mask / Mask of Truth)."},
        {"\uD83C\uDF09 Hyrule Field Bridge & Scrub",         "L,L",           "Plant a Magic Bean in soft soil; 20-Stick Business Scrub below bridge."},
        {"\uD83C\uDFB5 Skull Kid (Heart Piece #6)",          "L",             "Stand on the small stump and play Saria's Song (or sell Skull Mask)."},
        {"\uD83C\uDFAF 2 Skull Kids (HP #7) & Target",       "R",             "Repeat their Ocarina tune for HP #7; hit hanging target 3x100 for Bullet Bag."},
    };

    private static String compassLabel(float yawRad) {
        double deg = (Math.toDegrees(yawRad) % 360.0 + 360.0) % 360.0;
        String[] dirs = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        return dirs[(int) Math.round(deg / 45.0) % 8];
    }

    private void updateLostWoodsGuide() {
        String rid = activeLiveRegionId();
        boolean inLw = "lost_woods".equals(rid);
        inLw &= guide.level != OotGuide.BLIND;
        lostWoodsToggleBtn.setVisibility(inLw ? View.VISIBLE : View.GONE);
        if (!inLw) {
            lostWoodsCard.setVisibility(View.GONE); if (zoomCol != null) zoomCol.setVisibility(View.VISIBLE);
            return;
        }
        lostWoodsToggleBtn.setText(showLostWoodsMaze ? "Show map" : "Maze guide");
        lostWoodsCard.setVisibility(showLostWoodsMaze ? View.VISIBLE : View.GONE);
        if (zoomCol != null) zoomCol.setVisibility(showLostWoodsMaze ? View.GONE : View.VISIBLE);   // (the guide lies over the map)
        if (!showLostWoodsMaze) return;

        if (liveUvOk || livePosOk) {
            float y = liveUvOk ? (drawUvInit ? drawUvYaw : liveUvYaw) : (drawPosInit ? drawYaw : liveYaw);
            lostWoodsHeadingBadge.setText("Facing " + compassLabel(y));
        } else {
            lostWoodsHeadingBadge.setText("From Kokiri Entrance");
        }
        if (lostWoodsList.getChildCount() == 0) rebuildLostWoodsRoutes();
    }

    private View zoomCol;
    private static String plain(String s) { int i = 0; while (i < s.length() && !Character.isLetterOrDigit(s.charAt(i))) i++; return s.substring(i); }   // (without the little picture in front)

    /** The way through the Lost Woods with the game's look: the turns of the chosen place one after the other, and the places below */
    private void mazeWithArt(Context ctx) {
        lostWoodsCard.removeAllViews(); android.graphics.drawable.LayerDrawable g = new android.graphics.drawable.LayerDrawable(new android.graphics.drawable.Drawable[]{new android.graphics.drawable.ColorDrawable(0xFF2E1E11), card(true)}); g.setLayerInset(0, mp(2), mp(2), mp(2), mp(2)); lostWoodsCard.setBackground(g); lostWoodsCard.setPadding(mp(16), mp(12), mp(16), mp(10)); String[] cur = LOST_WOODS_ROUTES[lostWoodsSelected];
        LinearLayout h = row(ctx, 10); TextView t = serif(ctx, plain(cur[0]).replaceAll("\\s*\\(.*\\)", ""), 25); t.setTextColor(0xFFFFF3D6); add(h, t, 0, WC, 1f, 0); if (lostWoodsHeadingBadge.getParent() instanceof android.view.ViewGroup) ((android.view.ViewGroup) lostWoodsHeadingBadge.getParent()).removeView(lostWoodsHeadingBadge);
        lostWoodsHeadingBadge.setBackground(plate(PLATE, PLATE_LINE, 999)); lostWoodsHeadingBadge.setTypeface(art.bold); lostWoodsHeadingBadge.setPadding(mp(16), mp(6), mp(16), mp(6)); ts(lostWoodsHeadingBadge, 14); add(h, lostWoodsHeadingBadge, WC, WC, 0, 10); lostWoodsCard.addView(h, new LinearLayout.LayoutParams(MP, WC));
        LinearLayout r = row(ctx, 4); String[] st = cur[1].split(",");
        for (int i = 0; i < st.length; i++) {
            LinearLayout c = col(ctx); c.setGravity(Gravity.CENTER_HORIZONTAL); c.setPadding(0, mp(7), 0, mp(6)); boolean left = "L".equals(st[i]), right = "R".equals(st[i]); c.setBackground(card(false)); PicView a = new PicView(ctx, art.get("MenuArrow_00"), 0xFFFFD98C); a.setRotation(left ? 0 : right ? 180 : 90);
            if (arted("MenuArrow_00")) c.addView(a, new LinearLayout.LayoutParams(mp(26), mp(26))); TextView w = most(label(ctx, left ? "Left" : right ? "Right" : "Ahead", 14, TEXT_MAIN, true), 14, 1.2f); add(c, w, WC, WC, 0, 4); add(r, c, 0, WC, 1f, 4);
        }
        add(lostWoodsCard, r, MP, WC, 0, 10); TextView tip = label(ctx, "From Kokiri Forest: " + cur[2], 15, 0xFFEBDCBB, false); add(lostWoodsCard, tip, MP, WC, 0, 8);
        ScrollView sv = new ScrollView(ctx); sv.setVerticalScrollBarEnabled(false); LinearLayout l = col(ctx); sv.addView(l, new LayoutParams(MP, WC)); add(lostWoodsCard, sv, MP, 0, 1f, 10);
        for (int i = 0; i < LOST_WOODS_ROUTES.length; i++) {
            if (i == lostWoodsSelected) continue; final int k = i; LinearLayout e = row(ctx, 10); e.setPadding(mp(14), 0, mp(14), 0); e.setBackground(card(false)); TextView n = label(ctx, plain(LOST_WOODS_ROUTES[i][0]), 16, TEXT_MAIN, true); n.setSingleLine(true); n.setEllipsize(TextUtils.TruncateAt.END); add(e, n, 0, WC, 1f, 0);
            add(e, icon(ctx, IconView.CHEVRON_RIGHT, GOLD_DIM), mp(16), mp(16), 0, 8); e.setOnClickListener(v -> { lostWoodsSelected = k; rebuildLostWoodsRoutes(); }); add(l, e, MP, mp(46), 0, 6);
        }
    }

    private void rebuildLostWoodsRoutes() {
        Context ctx = getContext(); if (art != null && art.bold != null) { mazeWithArt(ctx); return; }
        String[] cur = LOST_WOODS_ROUTES[lostWoodsSelected];
        lostWoodsRouteTitle.setText(cur[0]);
        lostWoodsRouteTip.setText("From Kokiri Entrance: " + cur[2]);

        lostWoodsStepsRow.removeAllViews();
        String[] steps = cur[1].split(",");
        for (int i = 0; i < steps.length; i++) {
            String s = steps[i];
            String lbl = "R".equals(s) ? "\u25B6 RIGHT" : ("L".equals(s) ? "\u25C0 LEFT" : "\u25B2 STRAIGHT");
            int col = "R".equals(s) ? ACCENT_GOLD : ("L".equals(s) ? ACCENT_CYAN : ACCENT_DONE);
            TextView tv = pillText(ctx, BG_ROOT, col);
            tv.setText((i + 1) + ". " + lbl);
            LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                    LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            slp.rightMargin = dp(5);
            lostWoodsStepsRow.addView(tv, slp);
        }

        lostWoodsList.removeAllViews();
        for (int i = 0; i < LOST_WOODS_ROUTES.length; i++) {
            final int idx = i;
            boolean sel = (i == lostWoodsSelected);
            LinearLayout row = new LinearLayout(ctx);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setBackground(roundRect(sel ? 0x2638D9F5 : BG_CARD_ALT, sel ? ACCENT_CYAN : STROKE_DIM, dp(7)));
            row.setPadding(dp(8), dp(6), dp(8), dp(6));
            LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            rlp.bottomMargin = dp(4);

            TextView nm = new TextView(ctx);
            nm.setText(LOST_WOODS_ROUTES[i][0]);
            nm.setTextColor(sel ? TEXT_MAIN : TEXT_MUTED);
            tsSp(nm, 11);
            nm.setTypeface(sel ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
            nm.setSingleLine(true);
            nm.setEllipsize(TextUtils.TruncateAt.END);
            row.addView(nm, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

            TextView seq = new TextView(ctx);
            seq.setText(LOST_WOODS_ROUTES[i][1].replace(",", "\u2192"));
            seq.setTextColor(sel ? ACCENT_GOLD : ACCENT_CYAN);
            tsSp(seq, 10.5f);
            seq.setTypeface(Typeface.DEFAULT_BOLD);
            LinearLayout.LayoutParams qlp = new LinearLayout.LayoutParams(
                    LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            qlp.leftMargin = dp(6);
            row.addView(seq, qlp);

            row.setOnClickListener(v -> {
                lostWoodsSelected = idx;
                rebuildLostWoodsRoutes();
            });
            lostWoodsList.addView(row, rlp);
        }
    }

    private void returnToLiveNav() {
        if (liveRegionId == null) return;
        followLiveArea = true;
        liveFollowBtn.setText("Live \u25CF");
        liveFollowBtn.setTextColor(ACCENT_CYAN);
        selectedRegionId = liveRegionId;
        selectedPinId = null;
        hintExpanded = false;
        stopSpeech();
        updateRegionCard();
        loadAreaMapAsync();
        rebuildLiveSidePanel(true);
        updateLivePinBar();
        radarView.invalidate();
    }

    private String activeLiveRegionId() {
        if (followLiveArea && liveRegionId != null) return liveRegionId;
        return selectedRegionId != null ? selectedRegionId : (liveRegionId != null ? liveRegionId : "field");
    }

    private void rebuildLiveSidePanel(boolean force) {
        String rid = activeLiveRegionId();
        String key = rid + "|" + selectedPinId + "|" + liveSk + "|" + liveMaxLife + "|" + liveOk
                + "|" + liveEraOnly + "|" + liveNightOnly + "|" + liveKindFilter + "|" + adultTimeline
                + "|" + liveShowAllPins;
        if (!force && key.equals(lastLiveSideKey)) return;
        lastLiveSideKey = key;

        Context ctx = getContext();
        rebuildLiveFilterRow();
        liveSideList.removeAllViews();
        CompanionData.Region r = CompanionData.regionById(rid);
        String rName = r != null ? r.name : "Hyrule";

        int skDone = 0, skTot = 0, hpDone = 0, hpTot = 0, upDone = 0, upTot = 0;
        for (CompanionData.Item it : CompanionData.SKULLTULAS) {
            if (it.regionId.equals(rid)) { skTot++; if (isDone(it.id)) skDone++; }
        }
        for (CompanionData.Item it : CompanionData.HEART_PIECES) {
            if (it.regionId.equals(rid)) { hpTot++; if (isDone(it.id)) hpDone++; }
        }
        for (CompanionData.Item it : CompanionData.UPGRADES) {
            if (it.regionId.equals(rid)) { upTot++; if (isDone(it.id)) upDone++; }
        }

        int totAll = skTot + hpTot + upTot;
        int doneAll = skDone + hpDone + upDone;
        int pct = totAll > 0 ? Math.round((doneAll * 100f) / totAll) : 100;
        liveSideHeader.setText(rName + "  (" + skDone + "/" + skTot + " \u2022 " + hpDone + "/" + hpTot
                + (upTot > 0 ? " \u2022 \u2605" + upDone + "/" + upTot : "") + ")");
        liveSideHeader.setTextColor((doneAll == totAll && totAll > 0) ? ACCENT_DONE : ACCENT_GOLD);
        liveProgressPct.setText(totAll > 0 ? (pct + "%") : "\u2605");
        liveProgressPct.setTextColor(pct >= 100 ? ACCENT_DONE : ACCENT_GOLD);
        liveProgressFill.setBackground(roundRect(pct >= 100 ? ACCENT_DONE : ACCENT_GOLD, 0, dp(3)));
        liveProgressFill.post(() -> {
            View parent = (View) liveProgressFill.getParent();
            if (parent != null && parent.getWidth() > 0) {
                int wFill = Math.max(dp(2), (int) (parent.getWidth() * (pct / 100f)));
                LayoutParams flp = (LayoutParams) liveProgressFill.getLayoutParams();
                if (flp.width != wFill) { flp.width = wFill; liveProgressFill.setLayoutParams(flp); }
            }
        });

        if (isAllCollectedLive()) {
            TextView cg = new TextView(ctx);
            cg.setText("\u2605 All 100 SK & 20 Hearts Collected!\nCongratulations!");
            cg.setTextColor(ACCENT_DONE);
            tsSp(cg, 11.5f);
            cg.setTypeface(Typeface.DEFAULT_BOLD);
            cg.setPadding(dp(4), dp(4), dp(4), dp(8));
            liveSideList.addView(cg);
        }

        if (totAll == 0) {
            TextView empty = new TextView(ctx);
            empty.setText("No collectibles or upgrades in this area.");
            empty.setTextColor(TEXT_MUTED);
            tsSp(empty, 11);
            empty.setPadding(dp(2), dp(6), dp(2), dp(6));
            liveSideList.addView(empty);
            return;
        }

        int added = 0;
        added += addSideCollectibles(ctx, rid, CompanionData.SKULLTULAS, "\uD83D\uDD77 ", ACCENT_GOLD);
        added += addSideCollectibles(ctx, rid, CompanionData.HEART_PIECES, "\u2665 ", ACCENT_HEART);
        added += addSideCollectibles(ctx, rid, CompanionData.UPGRADES, "\u2605 ", ACCENT_UPG);
        added += addSideCollectibles(ctx, rid, CompanionData.BEANS, "\u2618 ", ACCENT_BEAN);
        if (added == 0) {
            TextView empty = new TextView(ctx);
            empty.setText("No collectibles match active filters.");
            empty.setTextColor(TEXT_MUTED);
            tsSp(empty, 10.5f);
            empty.setPadding(dp(2), dp(6), dp(2), dp(6));
            liveSideList.addView(empty);
        }
    }

    private int addSideCollectibles(Context ctx, String rid, CompanionData.Item[] items, String icon, int accent) {
        int count = 0;
        for (CompanionData.Item it : items) {
            if (!it.regionId.equals(rid) || !matchesLiveFilter(it)) continue;
            boolean done = isDone(it.id);
            if (done && !liveShowAllPins && !it.id.equals(selectedPinId)) continue;
            count++;
            TextView row = new TextView(ctx);
            String era = it.era == CompanionData.ERA_CHILD ? " [C]"
                    : (it.era == CompanionData.ERA_ADULT ? " [A]" : "");
            String night = it.nightOnly ? " \u263D" : "";
            row.setText((done ? "\u2611 " : "\u2610 ") + icon + it.title + era + night);
            row.setTextColor(done ? 0xFF6B778D : accent);
            tsSp(row, 11);
            row.setPadding(dp(4), dp(4), dp(4), dp(4));
            row.setOnClickListener(v -> {
                if (it.id.equals(selectedPinId)) {
                    hintExpanded = !hintExpanded;
                } else {
                    selectedPinId = it.id;
                    hintExpanded = true;
                }
                updateLivePinBar();
                rebuildLiveSidePanel(true);
                radarView.invalidate();
            });
            if (it.id.equals(selectedPinId)) {
                row.setBackground(roundRect(0x2838D9F5, ACCENT_CYAN, dp(6)));
            }
            liveSideList.addView(row);
        }
        return count;
    }

    private boolean isAllCollectedLive() {
        return liveOk && liveSk >= 100 && liveMaxLife >= 80;
    }

    private void toggleRegionComplete() {
        if (selectedRegionId == null) return;
        boolean allDone = true;
        for (CompanionData.Item it : CompanionData.SKULLTULAS) {
            if (it.regionId.equals(selectedRegionId) && !isDone(it.id)) { allDone = false; break; }
        }
        if (allDone) {
            for (CompanionData.Item it : CompanionData.HEART_PIECES) {
                if (it.regionId.equals(selectedRegionId) && !isDone(it.id)) { allDone = false; break; }
            }
        }
        boolean target = !allDone;
        SharedPreferences.Editor ed = prefs.edit();
        for (CompanionData.Item it : CompanionData.SKULLTULAS) {
            if (it.regionId.equals(selectedRegionId)) ed.putBoolean(titleKey + it.id, target);
        }
        for (CompanionData.Item it : CompanionData.HEART_PIECES) {
            if (it.regionId.equals(selectedRegionId)) ed.putBoolean(titleKey + it.id, target);
        }
        ed.apply();
        updateCounters();
        updateRegionCard();
        mapView.invalidate();
    }

    private void markAllKindDone(int kind) {
        SharedPreferences.Editor ed = prefs.edit();
        CompanionData.Item[] items = (kind == CompanionData.KIND_SKULLTULA)
                ? CompanionData.SKULLTULAS : CompanionData.HEART_PIECES;
        for (CompanionData.Item it : items) ed.putBoolean(titleKey + it.id, true);
        ed.apply();
        updateCounters();
        updateRegionCard();
        updateAreaCollectiblesOverlay();
        mapView.invalidate();
        rebuildList();
    }

    private void focusRegionOnMap(String regionId) {
        selectedRegionId = regionId;
        if (liveRegionId != null && !liveRegionId.equals(regionId)) {
            followLiveArea = false;
            CompanionData.Region lr = CompanionData.regionById(liveRegionId);
            liveFollowBtn.setText("\u21A9 " + (lr != null ? lr.shortLabel : "Live"));
            liveFollowBtn.setTextColor(ACCENT_GOLD);
        }
        selectTab(TAB_MAP);
        mapView.centerOnRegion(regionId, 2.1f);
        updateRegionCard();
    }

    private void toggleTimeline() {
        setAdultTimeline(!adultTimeline);
    }

    private void setAdultTimeline(boolean adult) {
        if (adultTimeline == adult) return;
        adultTimeline = adult;
        timelineToggleBtn.setText(adultTimeline ? "Adult Map \u21C4" : "Child Map \u21C4");
        timelineToggleBtn.setTextColor(adultTimeline ? ACCENT_GOLD : ACCENT_DONE);
        if (areaMapMode || activeTab == TAB_RADAR) loadAreaMapAsync();
        else mapView.invalidate();
    }

    private void toggleFollowLive() {
        followLiveArea = !followLiveArea;
        liveFollowBtn.setText(followLiveArea ? "Live \u25CF" : "Manual");
        liveFollowBtn.setTextColor(followLiveArea ? ACCENT_CYAN : TEXT_MUTED);
        if (followLiveArea && liveRegionId != null) {
            selectedRegionId = liveRegionId;
            if (areaMapMode) openAreaMapFor(liveRegionId, true);
            else {
                updateRegionCard();
                mapView.centerOnRegion(liveRegionId, 1.8f);
            }
        }
    }

    private void toggleAreaMapMode() {
        if (areaMapMode) {
            exitAreaMap();
        } else {
            String target = (followLiveArea && liveRegionId != null) ? liveRegionId
                    : (selectedRegionId != null ? selectedRegionId : "field");
            openAreaMapFor(target, followLiveArea);
        }
    }

    private void openAreaMapFor(String regionId, boolean keepFollow) {
        CompanionData.Region r = CompanionData.regionById(regionId);
        if (r == null || r.romfsMap(adultTimeline) == null) {
            r = CompanionData.regionById("field");
        }
        if (r == null) return;
        selectedRegionId = r.id;
        followLiveArea = keepFollow;
        liveFollowBtn.setText(followLiveArea ? "Live \u25CF" : "Manual");
        liveFollowBtn.setTextColor(followLiveArea ? ACCENT_CYAN : TEXT_MUTED);
        areaMapMode = true;
        mapModeBtn.setText("\u2190 World Map");
        mapModeBtn.setTextColor(ACCENT_GOLD);
        areaCollectiblesBtn.setVisibility(View.VISIBLE);
        mapView.resetZoom();
        updateRegionCard();
        updateAreaCollectiblesOverlay();
        loadAreaMapAsync();
    }

    private void exitAreaMap() {
        areaMapMode = false;
        mapModeBtn.setText("In-Game Map \u2197");
        mapModeBtn.setTextColor(ACCENT_CYAN);
        areaCollectiblesBtn.setVisibility(View.GONE);
        areaCollectiblesScroll.setVisibility(View.GONE);
        mapView.resetZoom();
        updateRegionCard();
        mapView.invalidate();
    }

    private void stepAreaMap(int delta) {
        int cur = 0;
        for (int i = 0; i < CompanionData.REGIONS.length; i++) {
            if (CompanionData.REGIONS[i].id.equals(selectedRegionId)) { cur = i; break; }
        }
        int n = CompanionData.REGIONS.length;
        for (int step = 1; step <= n; step++) {
            int idx = (cur + delta * step % n + n) % n;
            CompanionData.Region r = CompanionData.REGIONS[idx];
            if (r.romfsMap(adultTimeline) != null) {
                openAreaMapFor(r.id, false);
                return;
            }
        }
    }

    private void updateAreaCollectiblesOverlay() {
        if (!areaMapMode || selectedRegionId == null) {
            areaCollectiblesScroll.setVisibility(View.GONE);
            return;
        }
        areaCollectiblesBtn.setTextColor(showAreaCollectibles ? ACCENT_GOLD : TEXT_MUTED);
        if (!showAreaCollectibles) {
            areaCollectiblesScroll.setVisibility(View.GONE);
            return;
        }
        Context ctx = getContext();
        areaCollectiblesList.removeAllViews();

        int skDone = 0, skTot = 0, hpDone = 0, hpTot = 0;
        for (CompanionData.Item it : CompanionData.SKULLTULAS) {
            if (it.regionId.equals(selectedRegionId)) { skTot++; if (isDone(it.id)) skDone++; }
        }
        for (CompanionData.Item it : CompanionData.HEART_PIECES) {
            if (it.regionId.equals(selectedRegionId)) { hpTot++; if (isDone(it.id)) hpDone++; }
        }
        if (skTot == 0 && hpTot == 0) {
            areaCollectiblesScroll.setVisibility(View.GONE);
            return;
        }
        areaCollectiblesScroll.setVisibility(View.VISIBLE);

        TextView hdr = new TextView(ctx);
        boolean allDone = (skDone == skTot && hpDone == hpTot)
                || (liveOk && liveSk >= 100 && liveMaxLife >= 80);
        hdr.setText(allDone
                ? "\u2605 Area Complete! (SK " + skDone + "/" + skTot + " \u2022 HP " + hpDone + "/" + hpTot + ")"
                : "SK " + skDone + "/" + skTot + "   \u2022   HP " + hpDone + "/" + hpTot);
        hdr.setTextColor(allDone ? ACCENT_DONE : ACCENT_GOLD);
        tsSp(hdr, 11);
        hdr.setTypeface(Typeface.DEFAULT_BOLD);
        hdr.setPadding(0, 0, 0, dp(4));
        areaCollectiblesList.addView(hdr);

        addCompactCollectibles(ctx, CompanionData.SKULLTULAS, "\uD83D\uDD77 ", ACCENT_GOLD);
        addCompactCollectibles(ctx, CompanionData.HEART_PIECES, "\u2665 ", ACCENT_HEART);
    }

    private void addCompactCollectibles(Context ctx, CompanionData.Item[] items, String icon, int accent) {
        for (CompanionData.Item it : items) {
            if (!it.regionId.equals(selectedRegionId)) continue;
            boolean done = isDone(it.id);
            TextView row = new TextView(ctx);
            String era = it.era == CompanionData.ERA_CHILD ? " [C]"
                    : (it.era == CompanionData.ERA_ADULT ? " [A]" : "");
            String night = it.nightOnly ? " \u263D" : "";
            row.setText((done ? "\u2611 " : "\u2610 ") + icon + it.title + era + night);
            row.setTextColor(done ? 0xFF6B778D : accent);
            tsSp(row, 10.5f);
            row.setSingleLine(true);
            row.setEllipsize(TextUtils.TruncateAt.END);
            row.setPadding(dp(2), dp(3), dp(2), dp(3));
            row.setOnClickListener(v -> toggleDone(it.id));
            areaCollectiblesList.addView(row);
        }
    }

    private long areaMapSince;
    private Bitmap paper;               // the parchment under the map; null: the companion's own dark ground
    private void loadAreaMapAsync() {
        CompanionData.Region r = CompanionData.regionById(selectedRegionId);
        // Prefer the exact RomFS map variant the game opened for THIS specific region (e.g. _01 vs _00),
        // never leaking a previous region's map path across area transitions!
        final String fallbackPath = (r != null) ? r.romfsMap(adultTimeline) : null;
        final String regionLiveMap = (selectedRegionId != null) ? liveMapByRegion.get(selectedRegionId) : null;
        final String relPath = (regionLiveMap != null && !regionLiveMap.isEmpty() && (r == null || !r.dungeon || regionLiveMap.endsWith("_All.bntx.zs"))
                && ((adultTimeline && !regionLiveMap.contains("_Child")) || (!adultTimeline && !regionLiveMap.contains("_Adult"))))
                ? regionLiveMap : fallbackPath;
        if (relPath == null) {
            areaMapPath = null;
            areaMapBmp = null;
            areaMapLoading = false;
            areaMapError = "No in-game map for this area";
            mapView.invalidate();
            return;
        }
        if (relPath.equals(areaMapPath) && areaMapBmp != null) {
            areaMapLoading = false;
            areaMapError = null;
            refreshRomfsPinsAsync(true);
            mapView.invalidate();
            radarView.invalidate();
            return;
        }
        if (!relPath.equals(areaMapPath)) { floorMain = floorBack = null; floorAt = ""; areaMapBmp = null; areaMapSince = android.os.SystemClock.uptimeMillis(); }   // (the last area's map stayed under the new one until build 775, for good when that couldn't be read)
        areaMapPath = relPath;
        final boolean onPaper = art != null; final OotArt look = art; final int paperKind = OotArt.paperOf(selectedRegionId, r != null && r.dungeon, adultTimeline);
        areaMapLoading = true;
        areaMapError = null;
        selectedRomfsPin = null;
        mapView.invalidate();
        radarView.invalidate();
        final Context appCtx = getContext().getApplicationContext();
        // Prefer the crisp full 2000x1440 RomFS map texture (exact MapCaptureInfo canvas for both Link & all RomFS pins),
        // falling back to Mini_* only if the full map texture isn't present.
        final String miniFallback;
        int fieldIdx = relPath.indexOf("UI/CustomTex/Map/Field/");
        if (fieldIdx == 0) {
            String baseName = relPath.substring("UI/CustomTex/Map/Field/".length());
            miniFallback = baseName.startsWith("Mini_") ? null : ("UI/CustomTex/Map/Field/Mini_" + baseName);
        } else {
            miniFallback = null;
        }
        mapExec.execute(() -> {
            Bitmap bmp = onPaper ? AstcDecoder.sheet(appCtx, relPath, 1400) : AstcDecoder.loadOrExtract(appCtx, relPath);
            if (bmp == null && miniFallback != null) bmp = onPaper ? AstcDecoder.sheet(appCtx, miniFallback, 1067) : AstcDecoder.loadOrExtract(appCtx, miniFallback);
            final Bitmap resBmp = bmp, sheet = onPaper ? look.paper(paperKind) : null;
            post(() -> {
                if (!relPath.equals(areaMapPath) || onPaper != (art != null)) return;
                areaMapLoading = false; paper = sheet;
                if (resBmp != null) {
                    areaMapBmp = resBmp;
                    areaMapError = null;
                    refreshRomfsPinsAsync(true);
                } else {
                    areaMapError = "Launch game to extract in-game map";
                }
                mapView.invalidate();
                radarView.invalidate();
            });
        });
    }

    private static String regionToRomfsBanc(String rid, boolean adult) {
        if (rid == null) return null;
        switch (rid) {
            case "kokiri":     return adult ? "KokiriForest_Adult" : "KokiriForest_Child";
            case "lost_woods": return adult ? "LostWood_Adult" : "LostWood_Child";
            case "meadow":     return adult ? "SacredForestMeadow_Adult" : "SacredForestMeadow_Child";
            case "field":      return adult ? "HyruleField_Adult" : "HyruleField_Child";
            case "market":
            case "time_temple":return adult ? "Market_Adult" : "Market_Child";
            case "castle":     return adult ? "GanonCastle" : "HyruleCastle";
            case "ranch":      return adult ? "LonLonRanch_Adult" : "LonLonRanch_Child";
            case "kakariko":   return adult ? "KakarikoVillage_Adult" : "KakarikoVillage_Child";
            case "graveyard":  return adult ? "Graveyard_Adult" : "Graveyard_Child";
            case "trail":      return adult ? "DeathMountainTrail_Adult" : "DeathMountainTrail_Child";
            case "goron":      return adult ? "GoronCity_Adult" : "GoronCity_Child";
            case "crater":     return adult ? "DeathMountainCrater_Adult" : "DeathMountainCrater_Child";
            case "river":      return adult ? "ZoraRiver_Adult" : "ZoraRiver_Child";
            case "domain":     return adult ? "ZoraDomain_Adult" : "ZoraDomain_Child";
            case "fountain":   return adult ? "ZoraFountain_Adult" : "ZoraFountain_Child";
            case "lake":       return adult ? "LakeHylia_Adult" : "LakeHylia_Child";
            case "valley":     return adult ? "GerudoValley_Adult" : "GerudoValley_Child";
            case "fortress":   return "GerudoFortress_Adult";
            case "wasteland":  return adult ? "HountedWasteland_Adult" : "HountedWasteland_Child";
            case "colossus":   return adult ? "DesertColossus_Adult" : "DesertColossus_Child";
            case "deku":       return "InsideTheDekuTree";
            case "dodongo":    return "DodongoCavern";
            case "jabu":       return "InsideJabuJabuBelly";
            case "forest":     return "ForestTemple";
            case "fire":       return "FireTemple";
            case "ice":        return "IceCavern";
            case "water":      return "WaterTemple";
            case "well":       return "BottomOfTheWell";
            case "shadow":     return "ShadowTemple";
            case "spirit":     return "SpiritTemple";
            default:           return null;
        }
    }

    private String floorLabel(int fi) {
        if (fi < 0) return "";
        int rel = fi - mapBaseFloor;
        return rel >= 0 ? ((rel + 1) + "F") : ("B" + (-rel));
    }

    private String romfsPinLabel(RomfsPin p, String rid) {
        if (p == null) return "";
        switch (p.kind) {
            case 'S': return "Golden Skulltula";
            case 'H': return "Heart Piece";
            case 'F':
                if ("castle".equals(rid)) return adultTimeline ? "Great Fairy (Double Defense)" : "Great Fairy (Din's Fire)";
                if ("trail".equals(rid)) return "Great Fairy (Magic Meter)";
                if ("crater".equals(rid)) return "Great Fairy (Double Magic)";
                if ("fountain".equals(rid)) return "Great Fairy (Farore's Wind)";
                if ("colossus".equals(rid)) return "Great Fairy (Nayru's Love)";
                return "Great Fairy Fountain";
            case 'T': return "Treasure Chest";
            case 'U':
                switch (p.icon) {
                    case 3:  return "Gerudo Training Ground";
                    case 5:  return "Damp\u00E9's Race (Hookshot / HP)";
                    case 6:  return "Zora River Frogs (HP)";
                    case 7:  return "Horseback Archery (Quiver / HP)";
                    case 8:  return "Super Cucco Game (Bottle)";
                    case 9:  return "Lon Lon Obstacle Race";
                    case 20: return "Market Shooting Gallery (Seed Bag)";
                    case 21: return "Kakariko Shooting Gallery (Quiver)";
                    case 22: return "Bombchu Bowling (Bomb Bag / HP)";
                    case 23: return "Treasure Chest Game (HP)";
                    case 24: return "House of Skulltula (Wallets / HP)";
                    case 26: return "Heart-Pounding Gravedigging (HP)";
                    case 27: return "Zora Diving Game (Silver Scale)";
                    case 28: return "Fishing Pond (Golden Scale / HP)";
                    case 30: return "Poe Collector (Bottle)";
                    case 31: return "Skull Kid (HP)";
                    case 32: return "Running Man";
                    case 33: return "Forest Stage (Deku Upgrades)";
                    case 34: return "Magic Bean Salesman";
                    default: return "Upgrade / Activity";
                }
            default: return "Marker";
        }
    }

    private boolean isRomfsPinVisible(RomfsPin rp) {
        if (rp == null) return false;
        if (rp.done != 1 && !guide.pinsOpen(activeLiveRegionId())) return false;
        if (rp.kind == 'S' && !pinShowSk) return false;
        if (rp.kind == 'H' && !pinShowHp) return false;
        if ((rp.kind == 'F' || rp.kind == 'U') && !pinShowUp) return false;
        if (rp.kind == 'T' && !pinShowChest) return false;
        if (pinHideCollected && rp.done == 1) return false;
        if (selectedFloorFilter >= 0 && rp.floor >= 0 && rp.floor != selectedFloorFilter) return false;
        return true;
    }

    private int estimateLiveFloor() {
        if (!livePosOk || mapFloorCount <= 1) return -1;
        int best = 0;
        for (int fi = 0; fi < mapFloorCount && fi < mapFloorY.length; fi++) {
            if (liveY + 1.5f >= mapFloorY[fi]) best = fi;
        }
        return best;
    }

    private int computePinLayout(RectF dstRect, float scale, String rid) {
        if (romfsPins.isEmpty() || dstRect.width() < 10f || dstRect.height() < 10f) return 0;
        int n = 0;
        boolean checkElevation = (selectedFloorFilter < 0 && mapFloorCount > 1
                && livePosOk && rid != null && rid.equals(liveRegionId));
        int liveFl = checkElevation ? estimateLiveFloor() : -1;
        for (int i = 0; i < romfsPins.size() && n < MAX_DRAW_PINS; i++) {
            RomfsPin rp = romfsPins.get(i);
            if (!isRomfsPinVisible(rp)) continue;
            float bx = dstRect.left + Math.max(0.015f, Math.min(0.985f, rp.u)) * dstRect.width();
            float by = dstRect.top  + Math.max(0.015f, Math.min(0.985f, rp.v)) * dstRect.height();
            layPins[n] = rp;
            layBaseX[n] = bx; layBaseY[n] = by;
            layDrawX[n] = bx; layDrawY[n] = by;
            layOtherFloor[n] = (checkElevation && rp.floor >= 0 && liveFl >= 0 && rp.floor != liveFl);
            n++;
        }
        if (n <= 1) return n;
        // Micro-declutter overlapping pins in map canvas space (smoothly collapses back to exact coords as user zooms in)
        float invS = 1f / (float) Math.sqrt(Math.max(1f, scale));
        float minSep = dpf(14.5f) * invS;
        float maxDisp = dpf(20.0f) * invS;
        for (int iter = 0; iter < 5; iter++) {
            for (int i = 0; i < n; i++) {
                for (int j = i + 1; j < n; j++) {
                    float dx = layDrawX[j] - layDrawX[i];
                    float dy = layDrawY[j] - layDrawY[i];
                    float d2 = dx * dx + dy * dy;
                    if (d2 >= minSep * minSep) continue;
                    float ux, uy, push;
                    if (d2 < 0.04f) {
                        float ang = (i * 2.39996f) + (j * 1.17f);
                        ux = (float) Math.cos(ang);
                        uy = (float) Math.sin(ang);
                        push = minSep * 0.55f;
                    } else {
                        float d = (float) Math.sqrt(d2);
                        ux = dx / d;
                        uy = dy / d;
                        push = (minSep - d) * 0.52f;
                    }
                    layDrawX[i] -= ux * push; layDrawY[i] -= uy * push;
                    layDrawX[j] += ux * push; layDrawY[j] += uy * push;
                }
            }
            for (int i = 0; i < n; i++) {
                // Soft tether + clamp displacement so fanned pins always stay tight around their true coordinate
                float ox = layDrawX[i] - layBaseX[i];
                float oy = layDrawY[i] - layBaseY[i];
                float od = (float) Math.hypot(ox, oy);
                if (od > maxDisp) {
                    float s = maxDisp / od;
                    layDrawX[i] = layBaseX[i] + ox * s;
                    layDrawY[i] = layBaseY[i] + oy * s;
                }
                layDrawX[i] = Math.max(dstRect.left + dpf(7f) * invS, Math.min(dstRect.right - dpf(7f) * invS, layDrawX[i]));
                layDrawY[i] = Math.max(dstRect.top  + dpf(7f) * invS, Math.min(dstRect.bottom - dpf(7f) * invS, layDrawY[i]));
            }
        }
        return n;
    }

    private void drawVectorPinGlyph(Canvas c, char kind, float cx, float cy, float r, int color,
                                    Paint fillP, Paint strokeP) {
        fillP.setColor(color);
        strokeP.setColor(color);
        if (kind == 'S') {
            // Sculpted Gold Skulltula medallion (spider-skull silhouette + 6 legs + 2 dark eye dots)
            strokeP.setStrokeWidth(Math.max(1f, r * 0.22f));
            strokeP.setStrokeCap(Paint.Cap.ROUND);
            float[] ly = {-0.38f, 0.04f, 0.44f};
            float[] lx1 = {0.52f, 0.58f, 0.46f};
            float[] lx2 = {0.98f, 1.05f, 0.90f};
            float[] ly2 = {-0.62f, 0.08f, 0.72f};
            for (int k = 0; k < 3; k++) {
                c.drawLine(cx - r * lx1[k], cy + r * ly[k], cx - r * lx2[k], cy + r * ly2[k], strokeP);
                c.drawLine(cx + r * lx1[k], cy + r * ly[k], cx + r * lx2[k], cy + r * ly2[k], strokeP);
            }
            // Skull cranium + jaw
            c.drawCircle(cx, cy - r * 0.14f, r * 0.56f, fillP);
            RectF jaw = new RectF(cx - r * 0.34f, cy + r * 0.12f, cx + r * 0.34f, cy + r * 0.64f);
            c.drawRoundRect(jaw, r * 0.18f, r * 0.18f, fillP);
            // Dark eyes
            fillP.setColor(0xFF0E1420);
            c.drawCircle(cx - r * 0.21f, cy - r * 0.10f, r * 0.14f, fillP);
            c.drawCircle(cx + r * 0.21f, cy - r * 0.10f, r * 0.14f, fillP);
        } else if (kind == 'H') {
            // Crisp symmetric Bezier Heart Piece silhouette
            Path hp = new Path();
            float s = r * 0.92f;
            hp.moveTo(cx, cy + s * 0.78f);
            hp.cubicTo(cx - s * 1.15f, cy + s * 0.10f, cx - s * 1.05f, cy - s * 0.85f, cx, cy - s * 0.28f);
            hp.cubicTo(cx + s * 1.05f, cy - s * 0.85f, cx + s * 1.15f, cy + s * 0.10f, cx, cy + s * 0.78f);
            hp.close();
            c.drawPath(hp, fillP);
            // Subtle specular glint
            fillP.setColor(0x66FFFFFF);
            c.drawCircle(cx - s * 0.34f, cy - s * 0.24f, s * 0.14f, fillP);
        } else if (kind == 'F') {
            // Luminous 4-point Great Fairy sparkle
            Path sp = new Path();
            float outer = r * 0.96f, inner = r * 0.28f;
            sp.moveTo(cx, cy - outer);
            sp.quadTo(cx + inner * 0.6f, cy - inner * 0.6f, cx + outer, cy);
            sp.quadTo(cx + inner * 0.6f, cy + inner * 0.6f, cx, cy + outer);
            sp.quadTo(cx - inner * 0.6f, cy + inner * 0.6f, cx - outer, cy);
            sp.quadTo(cx - inner * 0.6f, cy - inner * 0.6f, cx, cy - outer);
            sp.close();
            c.drawPath(sp, fillP);
            fillP.setColor(0xDDFFFFFF);
            c.drawCircle(cx, cy, r * 0.22f, fillP);
        } else if (kind == 'U') {
            // Crisp 5-point Upgrade / Activity star
            Path st = new Path();
            float ro = r * 0.94f, ri = r * 0.42f;
            for (int k = 0; k < 10; k++) {
                double a = -Math.PI * 0.5 + k * (Math.PI / 5.0);
                float rad = (k % 2 == 0) ? ro : ri;
                float px = cx + (float) Math.cos(a) * rad;
                float py = cy + (float) Math.sin(a) * rad;
                if (k == 0) st.moveTo(px, py); else st.lineTo(px, py);
            }
            st.close();
            c.drawPath(st, fillP);
        } else {
            // Classic Dungeon Treasure Chest with arched lid & gold clasp
            RectF body = new RectF(cx - r * 0.82f, cy - r * 0.58f, cx + r * 0.82f, cy + r * 0.62f);
            c.drawRoundRect(body, r * 0.24f, r * 0.24f, fillP);
            strokeP.setColor(0xFF0E1420);
            strokeP.setStrokeWidth(Math.max(1f, r * 0.20f));
            c.drawLine(cx - r * 0.82f, cy - r * 0.04f, cx + r * 0.82f, cy - r * 0.04f, strokeP);
            fillP.setColor(0xFFFFE49E);
            RectF clasp = new RectF(cx - r * 0.20f, cy - r * 0.22f, cx + r * 0.20f, cy + r * 0.20f);
            c.drawRoundRect(clasp, r * 0.08f, r * 0.08f, fillP);
        }
    }

    private void drawRomfsPinsLayer(Canvas c, RectF dstRect, float scale, String rid,
                                    Paint fillP, Paint ringP) {
        String curBanc = regionToRomfsBanc(rid, adultTimeline);
        if (curBanc == null || !curBanc.equals(romfsPinsBanc) || romfsPins.isEmpty()) return;
        int n = computePinLayout(dstRect, scale, rid);
        if (n <= 0) return;

        float invS = 1f / (float) Math.sqrt(Math.max(1f, scale));
        float baseR = dpf(7.2f) * invS;

        // First pass: anchor dots & delicate leader stems for decluttered pins
        for (int i = 0; i < n; i++) {
            float dx = layDrawX[i] - layBaseX[i];
            float dy = layDrawY[i] - layBaseY[i];
            if (dx * dx + dy * dy <= (baseR * 0.42f) * (baseR * 0.42f)) continue;
            RomfsPin rp = layPins[i];
            int accent = pinAccentColor(rp);
            int alpha = (rp.done == 1 || layOtherFloor[i]) ? 0x55 : 0xAA;
            ringP.setColor((accent & 0x00FFFFFF) | (alpha << 24));
            ringP.setStrokeWidth(dpf(1.0f) * invS);
            c.drawLine(layBaseX[i], layBaseY[i], layDrawX[i], layDrawY[i], ringP);
            fillP.setColor((accent & 0x00FFFFFF) | (Math.min(0xEE, alpha + 0x33) << 24));
            c.drawCircle(layBaseX[i], layBaseY[i], dpf(1.8f) * invS, fillP);
        }

        // Three Z-passes: (0) dimmed/collected/other-floor, (1) active uncollected, (2) selected pin on top
        for (int pass = 0; pass < 3; pass++) {
            for (int i = 0; i < n; i++) {
                RomfsPin rp = layPins[i];
                boolean isSel = (rp == selectedRomfsPin);
                boolean collected = (rp.done == 1);
                boolean dim = collected || layOtherFloor[i];
                int targetPass = isSel ? 2 : (dim ? 0 : 1);
                if (targetPass != pass) continue;

                float px = layDrawX[i], py = layDrawY[i];
                int accent = pinAccentColor(rp);
                float pr = (rp.kind == 'T') ? baseR * 0.80f : baseR;
                if (collected) pr *= 0.82f;
                if (isSel) pr *= 1.18f;

                int alphaScale = (layOtherFloor[i] && !isSel) ? 120 : 255;
                Bitmap own = art == null ? null : art.get(OotArt.icon(rp.kind, rp.icon, collected));
                if (own != null) {   // the game's own icon, at the size its map gives it
                    float each = dpf(rp.kind == 'U' || rp.kind == 'F' ? 0.24f : 0.31f) * invS * (isSel ? 1.25f : 1f), rr = Math.max(own.getWidth(), own.getHeight()) * each / 2;
                    if (isSel) { fillP.setColor(0x66FFF0B0); c.drawCircle(px, py, rr * (1.5f + 0.12f * (float) Math.sin(pulseTick * 0.55)), fillP); ringP.setColor(0xFFFFF3D0); ringP.setStrokeWidth(dpf(1.8f) * invS); c.drawCircle(px, py, rr * 1.35f, ringP); }
                    pinPaint.setAlpha(alphaScale * (collected && !isSel ? 190 : 255) / 255); OotArt.put(c, own, px, py, rr, 0, pinPaint); continue;
                }

                // Soft elevation drop shadow
                fillP.setColor((0x66 * alphaScale / 255) << 24);
                c.drawCircle(px, py + dpf(1.4f) * invS, pr * 1.06f, fillP);

                // Pulsing outer selection halo
                if (isSel) {
                    float pulse = 1.0f + 0.16f * (float) Math.sin(pulseTick * 0.55);
                    fillP.setColor(0x3838D9F5);
                    c.drawCircle(px, py, pr * 1.75f * pulse, fillP);
                    ringP.setColor(0xEEFFFFFF);
                    ringP.setStrokeWidth(dpf(1.5f) * invS);
                    c.drawCircle(px, py, pr * 1.38f, ringP);
                }

                if (collected) {
                    // Sleek emerald check coin with crisp vector checkmark
                    fillP.setColor(applyAlpha(0xCC0D231C, alphaScale));
                    c.drawCircle(px, py, pr, fillP);
                    ringP.setColor(applyAlpha(isSel ? 0xFFFFFFFF : ACCENT_DONE, alphaScale));
                    ringP.setStrokeWidth(dpf(isSel ? 2.0f : 1.3f) * invS);
                    c.drawCircle(px, py, pr, ringP);
                    Path ck = new Path();
                    float cr = pr * 0.52f;
                    ck.moveTo(px - cr * 0.85f, py + cr * 0.05f);
                    ck.lineTo(px - cr * 0.15f, py + cr * 0.72f);
                    ck.lineTo(px + cr * 0.92f, py - cr * 0.65f);
                    ringP.setColor(applyAlpha(ACCENT_DONE, alphaScale));
                    ringP.setStrokeWidth(dpf(1.8f) * invS);
                    ringP.setStrokeCap(Paint.Cap.ROUND);
                    ringP.setStrokeJoin(Paint.Join.ROUND);
                    c.drawPath(ck, ringP);
                } else {
                    // Subtle colored outer glow + deep obsidian medallion + crisp rim + vector glyph
                    fillP.setColor(applyAlpha((accent & 0x00FFFFFF) | 0x38000000, alphaScale));
                    c.drawCircle(px, py, pr * 1.38f, fillP);
                    fillP.setColor(applyAlpha(0xF2101724, alphaScale));
                    c.drawCircle(px, py, pr, fillP);
                    // Subtle inner top bevel sheen
                    ringP.setColor(applyAlpha(0x28FFFFFF, alphaScale));
                    ringP.setStrokeWidth(dpf(0.8f) * invS);
                    c.drawCircle(px, py, pr * 0.82f, ringP);
                    // Outer metallic rim
                    ringP.setColor(applyAlpha(isSel ? 0xFFFFFFFF : accent, alphaScale));
                    ringP.setStrokeWidth(dpf(isSel ? 2.2f : 1.55f) * invS);
                    c.drawCircle(px, py, pr, ringP);
                    // Custom vector Canvas icon
                    drawVectorPinGlyph(c, rp.kind, px, py, pr * 0.62f,
                            applyAlpha(accent, alphaScale), fillP, ringP);
                }
            }
        }
    }

    private final Paint pinPaint = new Paint(Paint.FILTER_BITMAP_FLAG);

    private static int pinAccentColor(RomfsPin rp) {
        if (rp == null) return ACCENT_CYAN;
        switch (rp.kind) {
            case 'S': return ACCENT_GOLD;
            case 'H': return ACCENT_HEART;
            case 'F': return 0xFF34D399;
            case 'U': return ACCENT_AMBER;
            case 'T': return 0xFFD4A259;
            default:  return ACCENT_CYAN;
        }
    }

    private static int applyAlpha(int color, int scale255) {
        if (scale255 >= 255) return color;
        int a = ((color >>> 24) * scale255) / 255;
        return (color & 0x00FFFFFF) | (a << 24);
    }

    private String romfsPinDistanceLine(RomfsPin p, String rid) {
        if (p == null) return "";
        StringBuilder sb = new StringBuilder();
        if (livePosOk && mapProjOk && rid != null && rid.equals(liveRegionId)) {
            float wx = mapProjCx + (p.u - 0.5f) * mapProjW;
            float wz = mapProjCz + (p.v - 0.5f) * mapProjH;
            float dx = wx - liveX;
            float dz = wz - liveZ;
            float dist = (float) Math.hypot(dx, dz);
            // Map screen +X is East, +Z is South (-Z is North)
            double deg = (Math.toDegrees(Math.atan2(dx, -dz)) % 360.0 + 360.0) % 360.0;
            String[] dirs = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
            String dir = dirs[(int) Math.round(deg / 45.0) % 8];
            sb.append(Math.round(dist)).append(" m ").append(dir);
            float dy = p.y - liveY;
            if (Math.abs(dy) >= 2.5f) {
                sb.append(dy > 0 ? "  \u2022  \u25B2 +" : "  \u2022  \u25BC ")
                  .append(Math.round(dy)).append(" m");
            } else {
                sb.append("  \u2022  Same level");
            }
        }
        if (p.kind == 'S' || p.kind == 'H' || p.kind == 'F' || p.kind == 'U') {
            if (sb.length() > 0) sb.append("  \u2022  ");
            sb.append("Tap for Field Notes");
        }
        return sb.toString();
    }

    private void syncSidebarToRomfsPin(RomfsPin p) {
        if (p == null) return;
        int wantKind = -1;
        if (p.kind == 'S') wantKind = CompanionData.KIND_SKULLTULA;
        else if (p.kind == 'H') wantKind = CompanionData.KIND_HEART;
        else if (p.kind == 'F' || p.kind == 'U') wantKind = CompanionData.KIND_UPGRADE;
        if (wantKind >= 0) {
            liveKindFilter = wantKind;
            rebuildLiveSidePanel(true);
        }
    }

    private void cycleDungeonFloor() {
        if (mapFloorCount <= 1) { selectedFloorFilter = -1; return; }
        // Cycle through All (-1) and each floor that actually has pins (or all floors if empty)
        for (int step = 1; step <= mapFloorCount + 1; step++) {
            int next = selectedFloorFilter + step;
            if (next >= mapFloorCount) {
                selectedFloorFilter = -1;
                return;
            }
            boolean hasAny = false;
            for (int i = 0; i < romfsPins.size(); i++) {
                if (romfsPins.get(i).floor == next) { hasAny = true; break; }
            }
            if (hasAny) {
                selectedFloorFilter = next;
                return;
            }
        }
        selectedFloorFilter = -1;
    }

    private void refreshRomfsPinsAsync(boolean force) {
        String rid = activeLiveRegionId();
        final String banc = regionToRomfsBanc(rid, adultTimeline);
        if (banc == null) return;
        long now = System.currentTimeMillis();
        if (!force && banc.equals(romfsPinsBanc) && now - lastPinsRefreshMs < 2000L) return;
        lastPinsRefreshMs = now;
        final Bitmap bmp = areaMapBmp;
        final int tw = (bmp != null && !bmp.isRecycled()) ? bmp.getWidth() : 1067;
        final int th = (bmp != null && !bmp.isRecycled()) ? bmp.getHeight() : 1067;
        mapExec.execute(() -> {
            String raw;
            try { raw = Native.ootMapPins(banc, tw, th); }
            catch (Throwable t) { raw = ""; }
            if (raw == null || raw.isEmpty()) return;
            boolean pOk = false;
            float cx = 0f, cz = 0f, pw = 0f, ph = 0f;
            int baseFl = 0, flCnt = 0;
            final float[] flY = new float[8];
            java.util.ArrayList<RomfsPin> parsed = new java.util.ArrayList<>();
            for (String line : raw.split("\n")) {
                if (line.startsWith("MAP ")) {
                    String[] f = line.split(" ");
                    if (f.length >= 5) {
                        try {
                            cx = Float.parseFloat(f[1]);
                            cz = Float.parseFloat(f[2]);
                            pw = Float.parseFloat(f[3]);
                            ph = Float.parseFloat(f[4]);
                            pOk = (pw > 1f && ph > 1f);
                            if (f.length >= 7) {
                                baseFl = Integer.parseInt(f[5]);
                                flCnt = Math.max(0, Math.min(8, Integer.parseInt(f[6])));
                            }
                        } catch (NumberFormatException ignored) {}
                    }
                } else if (line.startsWith("FL ")) {
                    String[] f = line.split(" ");
                    if (f.length >= 3) {
                        try {
                            int fi = Integer.parseInt(f[1]);
                            if (fi >= 0 && fi < 8) flY[fi] = Float.parseFloat(f[2]);
                        } catch (NumberFormatException ignored) {}
                    }
                } else if (line.startsWith("P ")) {
                    String[] f = line.split(" ");
                    if (f.length >= 9 && f[1].length() == 1) {
                        try {
                            parsed.add(new RomfsPin(
                                    f[1].charAt(0),
                                    Float.parseFloat(f[2]),
                                    Float.parseFloat(f[3]),
                                    Integer.parseInt(f[4]),
                                    Integer.parseInt(f[5]),
                                    Integer.parseInt(f[6]),
                                    Float.parseFloat(f[7]),
                                    f[8]));
                        } catch (NumberFormatException ignored) {}
                    }
                }
            }
            final boolean fOk = pOk;
            final float fCx = cx, fCz = cz, fPw = pw, fPh = ph;
            final int fBaseFl = baseFl, fFlCnt = flCnt;
            post(() -> {
                String curBanc = regionToRomfsBanc(activeLiveRegionId(), adultTimeline);
                if (!banc.equals(curBanc)) return;
                boolean areaChanged = !banc.equals(romfsPinsBanc);
                romfsPinsBanc = banc;
                mapProjOk = fOk;
                mapProjCx = fCx; mapProjCz = fCz; mapProjW = fPw; mapProjH = fPh;
                mapBaseFloor = fBaseFl;
                mapFloorCount = fFlCnt;
                System.arraycopy(flY, 0, mapFloorY, 0, 8);
                if (areaChanged) selectedFloorFilter = -1;
                String selId = (selectedRomfsPin != null) ? selectedRomfsPin.idHex : null;
                char selKind = (selectedRomfsPin != null) ? selectedRomfsPin.kind : 0;
                romfsPins.clear();
                romfsPins.addAll(parsed);
                selectedRomfsPin = null;
                if (selId != null) {
                    for (RomfsPin rp : romfsPins) {
                        if (rp.kind == selKind && selId.equals(rp.idHex)) { selectedRomfsPin = rp; break; }
                    }
                }
                mapView.invalidate();
                radarView.invalidate();
            });
        });
    }

    private void jumpToLiveRegion() {
        if (liveRegionId == null) return;
        selectedRegionId = liveRegionId;
        updateRegionCard();
        if (activeTab == TAB_MAP) mapView.invalidate();
        else if (activeTab == TAB_SKULLTULAS || activeTab == TAB_HEARTS) {
            rebuildFilterBar();
            rebuildList();
        }
    }

    private void setDimmed(boolean d) {
        dimmed = d;
        dimOverlay.setVisibility(dimmed ? View.VISIBLE : View.GONE);
    }

    private boolean isDone(String itemId) {
        return prefs.getBoolean(titleKey + itemId, false);
    }

    private void toggleDone(String itemId) {
        boolean next = !isDone(itemId);
        prefs.edit().putBoolean(titleKey + itemId, next).apply();
        updateCounters();
        updateRegionCard();
        updateAreaCollectiblesOverlay();
        mapView.invalidate();
        rebuildList();
    }

    private void updateCounters() {
        int skDone = 0;
        for (CompanionData.Item it : CompanionData.SKULLTULAS) {
            if (isDone(it.id)) skDone++;
        }
        int hpDone = 0;
        for (CompanionData.Item it : CompanionData.HEART_PIECES) {
            if (isDone(it.id)) hpDone++;
        }
        if (liveOk && liveSk >= 0 && liveSk <= 100) {
            skCounter.setText("SK " + liveSk + "/100");
        } else {
            skCounter.setText("SK " + skDone + "/100");
        }
        if (liveOk && liveMaxLife > 0) {
            String curH = (liveLife % 4 == 0) ? String.valueOf(liveLife / 4)
                    : String.format("%.1f", liveLife / 4.0f);
            hpCounter.setText("\u2665 " + curH + "/" + (liveMaxLife / 4));
        } else {
            hpCounter.setText("HP " + hpDone + "/36 (+" + (hpDone / 4) + ")");
        }
    }

    private void selectTab(int tab) {
        activeTab = tab;
        for (int i = 0; i < 5; i++) {
            boolean sel = (i == activeTab);
            int accent = (i == TAB_SKULLTULAS) ? ACCENT_GOLD
                    : (i == TAB_HEARTS ? ACCENT_HEART
                    : (i == TAB_RADAR ? ACCENT_CYAN
                    : (i == TAB_NOTES ? ACCENT_GOLD : ACCENT_BLUE)));
            int selBg = (0x28 << 24) | (accent & 0x00FFFFFF);
            tabBtns[i].setTextColor(sel ? accent : TEXT_MUTED);
            tabBtns[i].setBackground(roundRect(sel ? selBg : Color.TRANSPARENT, sel ? accent : 0, dp(8)));
        }
        boolean isMap = (activeTab == TAB_MAP);
        boolean isRadar = (activeTab == TAB_RADAR);
        boolean isNotes = (activeTab == TAB_NOTES);
        boolean isList = !isMap && !isRadar && !isNotes;
        mapContainer.setVisibility(isMap ? View.VISIBLE : View.GONE);
        radarContainer.setVisibility(isRadar ? View.VISIBLE : View.GONE);
        filterBarScroll.setVisibility(isList ? View.VISIBLE : View.GONE);
        listScroll.setVisibility(isList ? View.VISIBLE : View.GONE);
        notesScroll.setVisibility(isNotes ? View.VISIBLE : View.GONE);
        if (isMap) {
            liveStrip.setVisibility(View.GONE);
            updateRegionCard();
            mapView.invalidate();
        } else if (isRadar) {
            updateLiveUi();
        } else if (isNotes) {
            liveStrip.setVisibility(View.GONE);
            rebuildNotesTab();
        } else {
            updateLiveUi();
            rebuildFilterBar();
            rebuildList();
            listScroll.scrollTo(0, 0);
        }
    }

    private void rebuildFilterBar() {
        filterBar.removeAllViews();
        if (liveRegionId != null) {
            CompanionData.Region lr = CompanionData.regionById(liveRegionId);
            String backLbl = "\u21A9 Nav: " + (lr != null ? lr.shortLabel : "Live");
            TextView backNav = chip(backLbl, false, ACCENT_CYAN);
            backNav.setTextColor(ACCENT_CYAN);
            backNav.setOnClickListener(v -> {
                selectTab(TAB_RADAR);
                returnToLiveNav();
            });
            filterBar.addView(backNav, chipLp());
        }
        if (liveRegionId != null && !liveRegionId.equals(selectedRegionId)) {
            CompanionData.Region lr = CompanionData.regionById(liveRegionId);
            String lbl = "\u25CF " + (lr != null ? lr.shortLabel : "Here");
            TextView hc = chip(lbl, false, ACCENT_CYAN);
            hc.setTextColor(ACCENT_CYAN);
            hc.setOnClickListener(v -> {
                selectedRegionId = liveRegionId;
                updateRegionCard();
                rebuildFilterBar();
                rebuildList();
            });
            filterBar.addView(hc, chipLp());
        }
        if (selectedRegionId != null) {
            CompanionData.Region r = CompanionData.regionById(selectedRegionId);
            String label = (r != null ? r.shortLabel : selectedRegionId) + " \u2715";
            TextView rc = chip(label, true, ACCENT_BLUE);
            rc.setOnClickListener(v -> {
                selectedRegionId = null;
                updateRegionCard();
                mapView.invalidate();
                rebuildFilterBar();
                rebuildList();
            });
            filterBar.addView(rc, chipLp());
        }
        String[] names = {"Remaining", "All", "Child", "Adult", "Night \u263D"};
        int[] vals = {FILTER_REMAINING, FILTER_ALL, FILTER_CHILD, FILTER_ADULT, FILTER_NIGHT};
        for (int i = 0; i < names.length; i++) {
            final int f = vals[i];
            boolean sel = (activeFilter == f);
            TextView c = chip(names[i], sel, activeTab == TAB_SKULLTULAS ? ACCENT_GOLD : ACCENT_HEART);
            c.setOnClickListener(v -> {
                activeFilter = f;
                rebuildFilterBar();
                rebuildList();
            });
            filterBar.addView(c, chipLp());
        }
    }

    private void updateRegionCard() {
        if (selectedRegionId == null) {
            regionTitle.setText(liveAreaRaw.isEmpty() ? "Tap any region on the map"
                    : "Here: " + CompanionData.formatAreaLabel(liveAreaRaw));
            regionStats.setText("Pinch or use +/- to zoom \u2022 Double-tap to focus");
            regionAreaBtn.setVisibility(View.GONE);
            regionSkBtn.setVisibility(View.GONE);
            regionHpBtn.setVisibility(View.GONE);
            regionDoneBtn.setVisibility(View.GONE);
            return;
        }
        CompanionData.Region r = CompanionData.regionById(selectedRegionId);
        if (r == null) return;
        int skRem = 0, skTot = 0, hpRem = 0, hpTot = 0;
        for (CompanionData.Item it : CompanionData.SKULLTULAS) {
            if (it.regionId.equals(r.id)) {
                skTot++;
                if (!isDone(it.id)) skRem++;
            }
        }
        for (CompanionData.Item it : CompanionData.HEART_PIECES) {
            if (it.regionId.equals(r.id)) {
                hpTot++;
                if (!isDone(it.id)) hpRem++;
            }
        }
        String hereTag = r.id.equals(liveRegionId) ? "  \u2022  HERE" : "";
        regionTitle.setText(r.name + hereTag);
        if (skTot == 0 && hpTot == 0) {
            regionStats.setText("Special / landmark area");
        } else {
            int doneA = (skTot - skRem) + (hpTot - hpRem);
            int pct = Math.round((doneA * 100f) / (skTot + hpTot));
            regionStats.setText("SK " + (skTot - skRem) + "/" + skTot
                    + "   \u2022   HP " + (hpTot - hpRem) + "/" + hpTot
                    + "   \u2022   " + pct + "%");
        }
        boolean hasRomfs = r.romfsMap(adultTimeline) != null;
        regionAreaBtn.setVisibility(hasRomfs ? View.VISIBLE : View.GONE);
        regionAreaBtn.setText(areaMapMode ? "Next \u25B6" : (r.dungeon ? "Dungeon" : "Area Map"));
        regionSkBtn.setVisibility(skTot > 0 ? View.VISIBLE : View.GONE);
        regionHpBtn.setVisibility(hpTot > 0 ? View.VISIBLE : View.GONE);
        regionDoneBtn.setVisibility((skTot + hpTot) > 0 ? View.VISIBLE : View.GONE);
    }

    private boolean matchesFilter(CompanionData.Item it) {
        if (selectedRegionId != null && !selectedRegionId.equals(it.regionId)) return false;
        boolean done = isDone(it.id);
        if (activeFilter == FILTER_REMAINING && done) return false;
        if (activeFilter == FILTER_CHILD && (it.era & CompanionData.ERA_CHILD) == 0) return false;
        if (activeFilter == FILTER_ADULT && (it.era & CompanionData.ERA_ADULT) == 0) return false;
        if (activeFilter == FILTER_NIGHT && !it.nightOnly) return false;
        return true;
    }

    private boolean isNoteTagOn(String rid, String tagKey) {
        return prefs.getBoolean(titleKey + "tag_" + rid + "_" + tagKey, false);
    }

    private void toggleNoteTag(String rid, String tagKey) {
        boolean next = !isNoteTagOn(rid, tagKey);
        prefs.edit().putBoolean(titleKey + "tag_" + rid + "_" + tagKey, next).apply();
        rebuildNotesTab();
    }

    private void jumpToNavRegion(String rid) {
        if (rid == null) return;
        followLiveArea = false;
        liveFollowBtn.setText("Manual");
        liveFollowBtn.setTextColor(TEXT_MUTED);
        selectedRegionId = rid;
        selectedPinId = null;
        hintExpanded = false;
        loadAreaMapAsync();
        selectTab(TAB_RADAR);
        rebuildLiveSidePanel(true);
        updateLivePinBar();
    }

    private LinearLayout notesCard(Context ctx, String title, int titleColor) {
        LinearLayout card = new LinearLayout(ctx);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(roundRect(BG_CARD, STROKE_GOLD, dp(10)));
        card.setPadding(dp(11), dp(9), dp(11), dp(9));
        LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        clp.bottomMargin = dp(8);
        card.setLayoutParams(clp);

        TextView hdr = new TextView(ctx);
        hdr.setText(title);
        hdr.setTextColor(titleColor);
        tsSp(hdr, 12.5f);
        hdr.setTypeface(Typeface.DEFAULT_BOLD);
        hdr.setPadding(0, 0, 0, dp(6));
        card.addView(hdr);
        return card;
    }

    private View statTile(Context ctx, String label, String value, int accent) {
        LinearLayout box = new LinearLayout(ctx);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER);
        box.setBackground(roundRect(BG_CARD_ALT, STROKE_DIM, dp(8)));
        box.setPadding(dp(6), dp(6), dp(6), dp(6));

        TextView v = new TextView(ctx);
        v.setText(value);
        v.setTextColor(accent);
        tsSp(v, 13);
        v.setTypeface(Typeface.DEFAULT_BOLD);
        v.setSingleLine(true);
        box.addView(v);

        TextView l = new TextView(ctx);
        l.setText(label);
        l.setTextColor(TEXT_MUTED);
        tsSp(l, 9.5f);
        l.setSingleLine(true);
        box.addView(l);
        return box;
    }

    private void rebuildNotesTab() {
        notesContainer.removeAllViews();
        Context ctx = getContext();

        int skChecked = 0, hpChecked = 0, upgChecked = 0;
        for (CompanionData.Item it : CompanionData.SKULLTULAS) if (isDone(it.id)) skChecked++;
        for (CompanionData.Item it : CompanionData.HEART_PIECES) if (isDone(it.id)) hpChecked++;
        for (CompanionData.Item it : CompanionData.UPGRADES) if (isDone(it.id)) upgChecked++;
        int skEffective = (liveOk && liveSk >= 0 && liveSk <= 100) ? liveSk : skChecked;
        int totalAll = 100 + 36 + CompanionData.UPGRADES.length;
        int totalDone = skEffective + hpChecked + upgChecked;
        int totalPct = Math.min(100, Math.round((totalDone * 100f) / totalAll));

        // 1. Live Adventure Stats & Completion Card (with sleek progress bars)
        LinearLayout statsCard = notesCard(ctx, "\u2726 Adventure Progress  \u2022  " + totalPct + "% Complete", ACCENT_GOLD);

        // Overall thin progress bar
        FrameLayout ovTrack = new FrameLayout(ctx);
        ovTrack.setBackground(roundRect(BG_CHIP, STROKE_DIM, dp(4)));
        View ovFill = new View(ctx);
        ovFill.setBackground(roundRect(totalPct >= 100 ? ACCENT_DONE : ACCENT_GOLD, 0, dp(4)));
        ovTrack.addView(ovFill, new LayoutParams(dp(2), LayoutParams.MATCH_PARENT));
        LinearLayout.LayoutParams ovLp = new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(6));
        ovLp.bottomMargin = dp(8);
        statsCard.addView(ovTrack, ovLp);
        final int fTotalPct = totalPct;
        ovFill.post(() -> {
            if (ovTrack.getWidth() > 0) {
                LayoutParams lp = (LayoutParams) ovFill.getLayoutParams();
                lp.width = Math.max(dp(4), (int) (ovTrack.getWidth() * (fTotalPct / 100f)));
                ovFill.setLayoutParams(lp);
            }
        });

        LinearLayout tileRow = new LinearLayout(ctx);
        tileRow.setOrientation(LinearLayout.HORIZONTAL);
        long elapsedS = Math.max(0L, (System.currentTimeMillis() - sessionStartMs) / 1000L);
        String timeStr = String.format(Locale.US, "%d:%02d", elapsedS / 60L, elapsedS % 60L);
        String distStr = sessionDistM >= 1000f
                ? String.format(Locale.US, "%.2f km", sessionDistM / 1000f)
                : String.format(Locale.US, "%.0f m", sessionDistM);
        String heartsStr = (liveOk && liveMaxLife > 0)
                ? (liveLife / 4) + "/" + (liveMaxLife / 4)
                : (hpChecked + "/36");
        String rupStr = liveOk ? String.valueOf(liveRupees) : "--";

        String[] tLabels = {"Skulltulas", "Hearts", "Rupees", "Session", "Walked"};
        String[] tVals   = {skEffective + "/100", heartsStr, rupStr, timeStr, distStr};
        int[]    tCols   = {ACCENT_GOLD, ACCENT_HEART, ACCENT_DONE, ACCENT_CYAN, TEXT_MAIN};
        for (int i = 0; i < tLabels.length; i++) {
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
            if (i > 0) lp.leftMargin = dp(5);
            tileRow.addView(statTile(ctx, tLabels[i], tVals[i], tCols[i]), lp);
        }
        statsCard.addView(tileRow);

        if (liveOk) {
            TextView pouch = new TextView(ctx);
            pouch.setText("Pouch:  Arrows " + liveArr + "  \u2022  Bombs " + liveBmb + "  \u2022  Chu " + liveChu
                    + "  \u2022  Nuts " + liveNut + "  \u2022  Seeds " + liveSed
                    + "  \u2022  Sticks " + liveStk + "  \u2022  Beans " + liveBean);
            pouch.setTextColor(TEXT_MUTED);
            tsSp(pouch, 10.5f);
            pouch.setPadding(dp(2), dp(7), dp(2), 0);
            statsCard.addView(pouch);
        }
        notesContainer.addView(statsCard);

        // 2. Gold Skulltula Reward Milestones Card
        LinearLayout mileCard = notesCard(ctx, "\uD83D\uDD77 Skulltula House Milestones (" + skEffective + "/100)", ACCENT_GOLD);
        for (int i = 0; i < CompanionData.SKULLTULA_MILESTONES.length; i += 2) {
            LinearLayout r = new LinearLayout(ctx);
            r.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            rlp.bottomMargin = dp(4);
            for (int j = 0; j < 2 && i + j < CompanionData.SKULLTULA_MILESTONES.length; j++) {
                CompanionData.Milestone m = CompanionData.SKULLTULA_MILESTONES[i + j];
                boolean unlocked = skEffective >= m.count;
                TextView pill = new TextView(ctx);
                pill.setText((unlocked ? "\u2713 " : "\u25CB ") + m.count + "  \u2014  " + m.reward);
                pill.setTextColor(unlocked ? ACCENT_DONE : TEXT_MUTED);
                tsSp(pill, 10.5f);
                pill.setTypeface(unlocked ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
                pill.setBackground(roundRect(unlocked ? 0x1E3FD48E : BG_CARD_ALT, unlocked ? 0x553FD48E : STROKE_DIM, dp(7)));
                pill.setPadding(dp(8), dp(5), dp(8), dp(5));
                LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
                if (j > 0) plp.leftMargin = dp(5);
                r.addView(pill, plp);
            }
            mileCard.addView(r, rlp);
        }
        notesContainer.addView(mileCard);

        // 3. One-Tap Area Reminders (Zero focus trap on dual-screen Presentation)
        String curRid = activeLiveRegionId();
        CompanionData.Region curReg = CompanionData.regionById(curRid);
        String curName = curReg != null ? curReg.name : "Hyrule";
        LinearLayout tagCard = notesCard(ctx, "\uD83D\uDCCC Quick Area Notes  \u2022  " + curName, ACCENT_CYAN);

        LinearLayout row1 = new LinearLayout(ctx); row1.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout row2 = new LinearLayout(ctx); row2.setOrientation(LinearLayout.HORIZONTAL);
        for (int i = 0; i < CompanionData.NOTE_TAGS.length; i++) {
            final String tk = CompanionData.NOTE_TAGS[i][0];
            final String tl = CompanionData.NOTE_TAGS[i][1];
            boolean on = isNoteTagOn(curRid, tk);
            TextView chipBtn = new TextView(ctx);
            chipBtn.setText(tl);
            tsSp(chipBtn, 10);
            chipBtn.setTypeface(Typeface.DEFAULT_BOLD);
            chipBtn.setTextColor(on ? BG_ROOT : TEXT_MAIN);
            chipBtn.setBackground(roundRect(on ? ACCENT_CYAN : BG_CHIP, on ? 0 : STROKE_DIM, dp(12)));
            chipBtn.setPadding(dp(8), dp(5), dp(8), dp(5));
            chipBtn.setOnClickListener(v -> toggleNoteTag(curRid, tk));
            LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            clp.rightMargin = dp(5);
            if (i < 4) row1.addView(chipBtn, clp);
            else row2.addView(chipBtn, clp);
        }
        HorizontalScrollView s1 = new HorizontalScrollView(ctx); s1.setHorizontalScrollBarEnabled(false); s1.addView(row1);
        HorizontalScrollView s2 = new HorizontalScrollView(ctx); s2.setHorizontalScrollBarEnabled(false); s2.addView(row2);
        LinearLayout.LayoutParams s1Lp = new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        s1Lp.bottomMargin = dp(5);
        tagCard.addView(s1, s1Lp);
        tagCard.addView(s2);

        // List all regions that have any saved reminder tags for instant recall
        int taggedRegions = 0;
        for (CompanionData.Region reg : CompanionData.REGIONS) {
            StringBuilder sb = new StringBuilder();
            for (String[] nt : CompanionData.NOTE_TAGS) {
                if (isNoteTagOn(reg.id, nt[0])) {
                    if (sb.length() > 0) sb.append("  \u2022  ");
                    sb.append(nt[1]);
                }
            }
            if (sb.length() > 0) {
                if (taggedRegions == 0) {
                    TextView sub = new TextView(ctx);
                    sub.setText("Saved across Hyrule (tap to open on Nav):");
                    sub.setTextColor(TEXT_MUTED);
                    tsSp(sub, 10);
                    sub.setPadding(0, dp(8), 0, dp(3));
                    tagCard.addView(sub);
                }
                taggedRegions++;
                final String targetRid = reg.id;
                TextView line = new TextView(ctx);
                line.setText(reg.name + ":  " + sb);
                line.setTextColor(TEXT_MAIN);
                tsSp(line, 10.5f);
                line.setBackground(roundRect(BG_CARD_ALT, STROKE_DIM, dp(7)));
                line.setPadding(dp(8), dp(5), dp(8), dp(5));
                line.setOnClickListener(v -> jumpToNavRegion(targetRid));
                LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(
                        LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
                llp.bottomMargin = dp(4);
                tagCard.addView(line, llp);
            }
        }
        notesContainer.addView(tagCard);

        // 4. Ocarina Songbook & Warp Quick-Sheet (All 12 Songs — 2026 Switch Remake Buttons)
        LinearLayout songCard = notesCard(ctx, "\uD83C\uDFB5 Ocarina Songbook (Switch: L\u00B7R\u00B7A\u00B7Y\u00B7X)  \u2022  Tap Warps", ACCENT_GOLD);
        for (int i = 0; i < CompanionData.SONGS.length; i += 2) {
            LinearLayout row = new LinearLayout(ctx);
            row.setOrientation(LinearLayout.HORIZONTAL);
            LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            rlp.bottomMargin = dp(5);
            for (int j = 0; j < 2 && i + j < CompanionData.SONGS.length; j++) {
                CompanionData.Song sg = CompanionData.SONGS[i + j];
                LinearLayout cell = new LinearLayout(ctx);
                cell.setOrientation(LinearLayout.VERTICAL);
                cell.setBackground(roundRect(BG_CARD_ALT, sg.warp ? 0x5538D9F5 : STROKE_DIM, dp(8)));
                cell.setPadding(dp(8), dp(6), dp(8), dp(6));

                TextView sn = new TextView(ctx);
                sn.setText(sg.name);
                sn.setTextColor(sg.warp ? ACCENT_CYAN : ACCENT_GOLD);
                tsSp(sn, 11);
                sn.setTypeface(Typeface.DEFAULT_BOLD);
                cell.addView(sn);

                TextView notesTv = new TextView(ctx);
                notesTv.setText(sg.notes);
                notesTv.setTextColor(TEXT_MAIN);
                tsSp(notesTv, 11.5f);
                notesTv.setTypeface(Typeface.DEFAULT_BOLD);
                notesTv.setPadding(0, dp(2), 0, dp(1));
                cell.addView(notesTv);

                TextView eff = new TextView(ctx);
                eff.setText(sg.effect);
                eff.setTextColor(TEXT_MUTED);
                tsSp(eff, 9.5f);
                eff.setSingleLine(true);
                eff.setEllipsize(TextUtils.TruncateAt.END);
                cell.addView(eff);

                if (sg.targetRegionId != null) {
                    cell.setOnClickListener(v -> jumpToNavRegion(sg.targetRegionId));
                }
                LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f);
                if (j > 0) clp.leftMargin = dp(5);
                row.addView(cell, clp);
            }
            songCard.addView(row, rlp);
        }
        notesContainer.addView(songCard);

        // 5. Upgrades, Bottles, Great Fairies & Gear Checklist
        int upgDone = 0;
        for (CompanionData.Item u : CompanionData.UPGRADES) if (isDone(u.id)) upgDone++;
        LinearLayout upgCard = notesCard(ctx,
                "\u2605 Upgrades, Bottles & Great Fairies (" + upgDone + "/" + CompanionData.UPGRADES.length + ")  \u2022  "
                        + (fullGuideMode ? "Full Guide" : "Hints"),
                ACCENT_UPG);
        for (CompanionData.Item u : CompanionData.UPGRADES) {
            boolean done = isDone(u.id);
            LinearLayout row = new LinearLayout(ctx);
            row.setOrientation(LinearLayout.HORIZONTAL);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setBackground(roundRect(done ? 0xFF10161F : BG_CARD_ALT, done ? 0xFF1D332B : STROKE_DIM, dp(7)));
            row.setPadding(dp(8), dp(6), dp(8), dp(6));
            LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            rlp.bottomMargin = dp(4);

            LinearLayout col = new LinearLayout(ctx);
            col.setOrientation(LinearLayout.VERTICAL);
            CompanionData.Region ur = CompanionData.regionById(u.regionId);
            String rLbl = ur != null ? ur.shortLabel : "";
            String eraLbl = u.era == CompanionData.ERA_CHILD ? " [Child]" : (u.era == CompanionData.ERA_ADULT ? " [Adult]" : "");
            TextView ut = new TextView(ctx);
            ut.setText((done ? "\u2611 " : "\u2610 ") + u.title + eraLbl + (rLbl.isEmpty() ? "" : "  \u2022  " + rLbl));
            ut.setTextColor(done ? TEXT_MUTED : ACCENT_UPG);
            tsSp(ut, 11.5f);
            ut.setTypeface(Typeface.DEFAULT_BOLD);
            col.addView(ut);

            String req = CompanionData.extractRequires(u);
            if (!req.isEmpty()) {
                TextView rq = new TextView(ctx);
                rq.setText("Requires: " + req);
                rq.setTextColor(ACCENT_AMBER);
                tsSp(rq, 9.5f);
                rq.setTypeface(Typeface.DEFAULT_BOLD);
                col.addView(rq);
            }

            TextView uh = new TextView(ctx);
            uh.setText(guidanceText(u));
            uh.setTextColor(done ? 0xFF5D6B82 : TEXT_MUTED);
            tsSp(uh, 10.5f);
            col.addView(uh);
            row.addView(col, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

            TextView navJump = miniTag(ctx, "Nav \u2197", ACCENT_CYAN);
            navJump.setOnClickListener(v -> {
                jumpToNavRegion(u.regionId);
                selectedPinId = u.id;
                hintExpanded = true;
                updateLivePinBar();
                rebuildLiveSidePanel(true);
                radarView.invalidate();
            });
            LinearLayout.LayoutParams jlp = new LinearLayout.LayoutParams(
                    LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            jlp.leftMargin = dp(6);
            row.addView(navJump, jlp);

            row.setOnClickListener(v -> {
                toggleDone(u.id);
                rebuildNotesTab();
            });
            upgCard.addView(row, rlp);
        }
        notesContainer.addView(upgCard);
    }

    private void rebuildList() {
        listContainer.removeAllViews();
        Context ctx = getContext();
        CompanionData.Item[] items = (activeTab == TAB_SKULLTULAS)
                ? CompanionData.SKULLTULAS : CompanionData.HEART_PIECES;
        int accent = (activeTab == TAB_SKULLTULAS) ? ACCENT_GOLD : ACCENT_HEART;

        // Celebratory 100% banner + 1-tap Sync All button when live save is maxed out
        int checkedCount = 0;
        for (CompanionData.Item it : items) if (isDone(it.id)) checkedCount++;
        boolean liveMaxed = (activeTab == TAB_SKULLTULAS && liveOk && liveSk >= 100)
                || (activeTab == TAB_HEARTS && liveOk && liveMaxLife >= 80);
        if (liveMaxed) {
            LinearLayout congrats = new LinearLayout(ctx);
            congrats.setOrientation(LinearLayout.HORIZONTAL);
            congrats.setGravity(Gravity.CENTER_VERTICAL);
            congrats.setPadding(dp(10), dp(8), dp(10), dp(8));
            congrats.setBackground(roundRect(0x263FD48E, ACCENT_DONE, dp(8)));
            LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            clp.bottomMargin = dp(6);
            TextView ct = new TextView(ctx);
            ct.setText(activeTab == TAB_SKULLTULAS
                    ? "\u2605 All 100 Gold Skulltulas Collected! Congratulations!"
                    : "\u2605 Max 20 Hearts Reached! Congratulations!");
            ct.setTextColor(ACCENT_DONE);
            tsSp(ct, 12);
            ct.setTypeface(Typeface.DEFAULT_BOLD);
            congrats.addView(ct, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));
            if (checkedCount < items.length) {
                TextView syncAll = pillText(ctx, BG_ROOT, ACCENT_DONE);
                syncAll.setText("Sync All \u2713");
                syncAll.setOnClickListener(v -> markAllKindDone(
                        activeTab == TAB_SKULLTULAS ? CompanionData.KIND_SKULLTULA : CompanionData.KIND_HEART));
                congrats.addView(syncAll);
            }
            listContainer.addView(congrats, clp);
        }

        // Compact remake sync notice at top of checklist
        TextView note = new TextView(ctx);
        if (activeTab == TAB_SKULLTULAS) {
            String livePart = (liveOk && liveSk >= 0) ? ("In-game: " + liveSk + "/100  \u2022  ") : "";
            note.setText(livePart + "Checked: " + checkedCount + "/100  \u2022  Tap 'Map \u2197' to locate");
        } else {
            String livePart = (liveOk && liveMaxLife > 0) ? ("Max Hearts: " + (liveMaxLife / 4) + "/20  \u2022  ") : "";
            note.setText(livePart + "Checked: " + checkedCount + "/36  \u2022  Tap 'Map \u2197' to locate");
        }
        note.setTextColor(TEXT_MUTED);
        tsSp(note, 11);
        note.setPadding(dp(4), dp(2), dp(4), dp(6));
        listContainer.addView(note);

        int shown = 0;
        for (CompanionData.Region r : CompanionData.REGIONS) {
            if (selectedRegionId != null && !selectedRegionId.equals(r.id)) continue;
            int totalInRegion = 0;
            int doneInRegion = 0;
            int visibleInRegion = 0;
            for (CompanionData.Item it : items) {
                if (!it.regionId.equals(r.id)) continue;
                totalInRegion++;
                if (isDone(it.id)) doneInRegion++;
                if (matchesFilter(it)) visibleInRegion++;
            }
            if (visibleInRegion == 0) continue;

            LinearLayout hdr = new LinearLayout(ctx);
            hdr.setOrientation(LinearLayout.HORIZONTAL);
            hdr.setGravity(Gravity.CENTER_VERTICAL);
            hdr.setPadding(dp(4), dp(10), dp(4), dp(4));

            TextView title = new TextView(ctx);
            title.setText(r.name + (r.id.equals(liveRegionId) ? "  \u25CF" : ""));
            title.setTextColor(r.id.equals(liveRegionId) ? ACCENT_CYAN : TEXT_MAIN);
            tsSp(title, 13);
            title.setTypeface(Typeface.DEFAULT_BOLD);
            hdr.addView(title, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

            TextView count = new TextView(ctx);
            count.setText(doneInRegion + "/" + totalInRegion);
            count.setTextColor(doneInRegion == totalInRegion ? ACCENT_DONE : accent);
            tsSp(count, 12);
            count.setTypeface(Typeface.DEFAULT_BOLD);
            hdr.addView(count);

            TextView mapJump = miniTag(ctx, "Map \u2197", ACCENT_CYAN);
            LinearLayout.LayoutParams mjp = new LinearLayout.LayoutParams(
                    LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            mjp.leftMargin = dp(8);
            mapJump.setOnClickListener(v -> focusRegionOnMap(r.id));
            hdr.addView(mapJump, mjp);
            listContainer.addView(hdr);

            for (CompanionData.Item it : items) {
                if (!it.regionId.equals(r.id) || !matchesFilter(it)) continue;
                listContainer.addView(itemRow(ctx, it, accent));
                shown++;
            }
        }

        if (shown == 0) {
            TextView empty = new TextView(ctx);
            empty.setText("No remaining entries in this view.");
            empty.setTextColor(ACCENT_DONE);
            tsSp(empty, 14);
            empty.setGravity(Gravity.CENTER);
            empty.setPadding(dp(16), dp(36), dp(16), dp(36));
            listContainer.addView(empty);
        }
    }

    private View itemRow(Context ctx, CompanionData.Item it, int accent) {
        boolean done = isDone(it.id);
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(10), dp(9), dp(10), dp(9));
        row.setBackground(roundRect(done ? 0xFF10161F : BG_CARD, done ? 0xFF1D332B : STROKE_DIM, dp(8)));

        LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
        rowLp.bottomMargin = dp(6);
        row.setLayoutParams(rowLp);

        TextView chk = new TextView(ctx);
        chk.setText(done ? "\u2713" : "");
        chk.setTextColor(BG_ROOT);
        tsSp(chk, 13);
        chk.setTypeface(Typeface.DEFAULT_BOLD);
        chk.setGravity(Gravity.CENTER);
        chk.setBackground(roundRect(done ? ACCENT_DONE : BG_ROOT, done ? 0 : accent, dp(6)));
        LinearLayout.LayoutParams chkLp = new LinearLayout.LayoutParams(dp(24), dp(24));
        chkLp.rightMargin = dp(10);
        row.addView(chk, chkLp);

        LinearLayout col = new LinearLayout(ctx);
        col.setOrientation(LinearLayout.VERTICAL);

        TextView title = new TextView(ctx);
        title.setText(it.title);
        title.setTextColor(done ? TEXT_MUTED : TEXT_MAIN);
        tsSp(title, 13);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        if (done) title.setPaintFlags(title.getPaintFlags() | Paint.STRIKE_THRU_TEXT_FLAG);
        col.addView(title);

        String req = CompanionData.extractRequires(it);
        if (!req.isEmpty()) {
            TextView rq = new TextView(ctx);
            rq.setText("Requires: " + req);
            rq.setTextColor(ACCENT_AMBER);
            tsSp(rq, 10);
            rq.setTypeface(Typeface.DEFAULT_BOLD);
            col.addView(rq);
        }

        TextView hint = new TextView(ctx);
        hint.setText(guidanceText(it));
        hint.setTextColor(done ? 0xFF5D6B82 : TEXT_MUTED);
        tsSp(hint, 11.5f);
        col.addView(hint);

        row.addView(col, new LinearLayout.LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f));

        LinearLayout tags = new LinearLayout(ctx);
        tags.setOrientation(LinearLayout.VERTICAL);
        tags.setGravity(Gravity.END);
        String eraLabel = it.era == CompanionData.ERA_CHILD ? "Child"
                : (it.era == CompanionData.ERA_ADULT ? "Adult" : "Any");
        TextView eraTag = miniTag(ctx, eraLabel, it.era == CompanionData.ERA_CHILD ? 0xFF34D399
                : (it.era == CompanionData.ERA_ADULT ? 0xFF818CF8 : TEXT_MUTED));
        tags.addView(eraTag);
        if (it.nightOnly) {
            TextView nightTag = miniTag(ctx, "Night", ACCENT_GOLD);
            LinearLayout.LayoutParams nlp = new LinearLayout.LayoutParams(
                    LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            nlp.topMargin = dp(3);
            tags.addView(nightTag, nlp);
        }
        LinearLayout.LayoutParams tagLp = new LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        tagLp.leftMargin = dp(8);
        row.addView(tags, tagLp);

        row.setOnClickListener(v -> toggleDone(it.id));
        return row;
    }

    private TextView pillText(Context ctx, int textColor, int bgColor) {
        TextView tv = new TextView(ctx);
        tv.setTextColor(textColor);
        tsSp(tv, 11f);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setPadding(dp(9), dp(4), dp(9), dp(4));
        int stroke = (bgColor == BG_CHIP) ? STROKE_DIM : ((0x48 << 24) | (textColor & 0x00FFFFFF));
        tv.setBackground(roundRect(bgColor, stroke, dp(12)));
        return tv;
    }

    private TextView chip(String text, boolean selected, int accent) {
        TextView tv = new TextView(getContext());
        tv.setText(text);
        tsSp(tv, 12);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setTextColor(selected ? BG_ROOT : TEXT_MUTED);
        tv.setPadding(dp(10), dp(5), dp(10), dp(5));
        tv.setBackground(roundRect(selected ? accent : BG_CHIP, selected ? 0 : STROKE_DIM, dp(14)));
        return tv;
    }

    private LinearLayout.LayoutParams chipLp() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        lp.rightMargin = dp(6);
        return lp;
    }

    private TextView miniTag(Context ctx, String text, int textColor) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTextColor(textColor);
        tsSp(tv, 10);
        tv.setTypeface(Typeface.DEFAULT_BOLD);
        tv.setPadding(dp(6), dp(2), dp(6), dp(2));
        tv.setBackground(roundRect(BG_CHIP, 0, dp(6)));
        return tv;
    }

    private GradientDrawable roundRect(int fillColor, int strokeColor, int radiusPx) {
        GradientDrawable gd = new GradientDrawable();
        gd.setColor(fillColor);
        gd.setCornerRadius(radiusPx);
        if (strokeColor != 0) gd.setStroke(dp(1), strokeColor);
        return gd;
    }

    private int dp(int v) {
        return (int) TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    private float dpf(float v) {
        return TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    // ===================================================================================================
    // Companion shell (build 676): one bottom dock (Map, This area, Checklist, Songs, Journal), the live
    // game map full screen with a Game map / Simple style switch, and four pages with large touch targets.
    // The live map view, telemetry, pins, Lost Woods guide and the saved checklist state are the ones
    // above; the shell only lays them out. Sizes are in units of the 540 x 620 mockup (mp()).
    // ===================================================================================================
    private static final int PAGE_MAP = 0, PAGE_AREA = 1, PAGE_CHECK = 2, PAGE_SONGS = 3, PAGE_JOURNAL = 4;
    private static final int GOLD_HI = 0xFFF9DC93, GOLD_DIM = 0xFFD6AE62, MUTED_HI = 0xFFCDB790;
    private static final int CARD = 0xFF2B1E14, CARD_LINE = 0xFF4E3922, GOLD_CARD = 0xFF3B2915, GOLD_LINE = 0xFF6B4F2B;
    private int page = PAGE_MAP;
    private float uiScale = 2f;
    private LinearLayout shell;
    private FrameLayout pageHost, mapPage;
    private LinearLayout areaPage, checkPage, songsPage, journalPage;
    private TextView fogBtn, tbArea, tbAge, tbHearts, tbRupees, styleGameBtn, styleSimpleBtn;
    private LinearLayout nearestCard;
    private IconView nearestIcon;
    private android.widget.ImageView nearestPic;   // the same with the game's own icons
    private HeartsView hearts;
    private TextView nearestKicker, nearestTitle, nearestDist, nearestDir;
    private final LinearLayout[] dockBtns = new LinearLayout[5];
    private final View[] dockIcons = new View[5];
    private final TextView[] dockLabels = new TextView[5];
    private final View[] dockBars = new View[5];
    private boolean simpleMap = false;
    private String areaPageRid = null;          // an area opened from the Journal; null = the live area
    private int areaFocusKind = -1;             // a map pin's kind: its items first on the area page
    private String expandedItemId = null;
    private int checkKind = CompanionData.KIND_SKULLTULA;
    private final java.util.HashSet<String> openRegions = new java.util.HashSet<>();
    private boolean warpsOpen = false;
    private String pageKey = "";

    private int mp(float v) { return Math.max(1, Math.round(v * uiScale)); }
    // Text size (2026-12-20, build 693): the player's choice in the top bar (A-/A+), kept in "text_scale". Every text size goes through ts()/tsSp(), which keep its base
    // size, so a change applies at once to the views alive and to the pages built after it; the map views' canvas text multiplies by textScale where it draws
    static final float[] TEXT_SCALES = {1f, 1.15f, 1.3f, 1.5f, 1.75f, 2f};
    private float textScale = 1f;
    private final java.util.WeakHashMap<TextView, float[]> textBase = new java.util.WeakHashMap<>();
    private void ts(TextView t, float size) { textBase.put(t, new float[]{size, 0}); t.setTextSize(TypedValue.COMPLEX_UNIT_PX, mp(size * textScale)); }
    /** The same, growing no further than most times its size: words in a frame of the game's that can't grow with them */
    private TextView most(TextView t, float size, float most) { textBase.put(t, new float[]{size, 2, most}); t.setTextSize(TypedValue.COMPLEX_UNIT_PX, mp(size * Math.min(textScale, most))); return t; }
    private void tsSp(TextView t, float sp) { textBase.put(t, new float[]{sp, 1}); t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp * textScale); }
    private int mpt(float v) { return mp(v * textScale); }
    private float spt(float sp) { return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, sp * textScale, getResources().getDisplayMetrics()); }
    private void setTextScale(float k) {
        textScale = k; prefs.edit().putFloat("text_scale", k).apply();
        for (java.util.Map.Entry<TextView, float[]> e : new java.util.ArrayList<>(textBase.entrySet())) {
            TextView t = e.getKey(); float[] b = e.getValue(); if (t == null) continue;
            if (b[1] == 2) most(t, b[0], b[2]); else if (b[1] == 0) t.setTextSize(TypedValue.COMPLEX_UNIT_PX, mp(b[0] * textScale)); else t.setTextSize(TypedValue.COMPLEX_UNIT_SP, b[0] * textScale);
        }
        pageKey = "";   // the pages are built again with the new size
        if (textSizeBtn != null) textSizeBtn.setText(textScaleLabel());
        requestLayout(); invalidateAll(this);
        if (shell != null) refreshShell(true);
    }
    private String textScaleLabel() { return "Aa " + Math.round(textScale * 100) + "%"; }
    private void stepTextScale(int dir) {
        int i = 0; for (int k = 0; k < TEXT_SCALES.length; k++) if (Math.abs(TEXT_SCALES[k] - textScale) < 0.01f) i = k;
        i = Math.max(0, Math.min(TEXT_SCALES.length - 1, i + dir));
        if (Math.abs(TEXT_SCALES[i] - textScale) > 0.01f) setTextScale(TEXT_SCALES[i]);
    }
    private static void invalidateAll(View v) {
        v.invalidate();
        if (v instanceof android.view.ViewGroup) { android.view.ViewGroup g = (android.view.ViewGroup) v; for (int i = 0; i < g.getChildCount(); i++) invalidateAll(g.getChildAt(i)); }
    }
    private TextView textSizeBtn;

    private void buildShell(Context ctx) {
        android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
        float k = Math.min(dm.widthPixels / 540f, dm.heightPixels / 620f);
        uiScale = (k > 0.6f && k < 6f) ? k : dpf(0.76f);
        simpleMap = prefs.getBoolean("map_style_simple", false);

        for (View v : new View[]{radarView, lostWoodsCard, lostWoodsToggleBtn, dimOverlay}) {
            if (v.getParent() instanceof android.view.ViewGroup) ((android.view.ViewGroup) v.getParent()).removeView(v);
        }
        shell = new LinearLayout(ctx);
        shell.setOrientation(LinearLayout.VERTICAL);
        shell.setBackgroundColor(BG_ROOT);
        addView(shell, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        addView(dimOverlay, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        dimOverlay.setText("Alpine \u2022 tap to wake");

        pageHost = new FrameLayout(ctx);
        shell.addView(pageHost, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f));
        shell.addView(buildDock(ctx), new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, mp(72)));

        mapPage = buildMapPage(ctx);
        pageHost.addView(mapPage, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        areaPage = newPage(ctx); checkPage = newPage(ctx); songsPage = newPage(ctx); journalPage = newPage(ctx);
        openRegions.add(liveRegionId != null ? liveRegionId : "field");
    }

    private LinearLayout newPage(Context ctx) {
        LinearLayout p = new LinearLayout(ctx);
        p.setOrientation(LinearLayout.VERTICAL);
        if (arted("SystemBg_05")) p.setBackground(new OotArt.Fill(art.get("SystemBg_05"), new android.graphics.Rect(24, 24, 696, 696), 0xFFFFE8D8, false, false)); else p.setBackgroundColor(BG_ROOT);
        p.setVisibility(View.GONE);
        pageHost.addView(p, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        return p;
    }

    // ---- small builders ----
    private TextView label(Context ctx, String s, float size, int color, boolean bold) {
        TextView t = new TextView(ctx);
        t.setText(s);
        ts(t, size);
        t.setTextColor(color);
        t.setIncludeFontPadding(false);
        Typeface f = art == null ? null : bold ? art.bold : art.text;
        if (f != null) t.setTypeface(f); else if (bold) t.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        return t;
    }

    private TextView serif(Context ctx, String s, float size) {
        TextView t = label(ctx, s, size, TEXT_MAIN, false);
        t.setTypeface(art != null && art.title != null ? art.title : Typeface.create(Typeface.SERIF, Typeface.NORMAL));
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        return t;
    }

    private boolean arted(String... n) { return art != null && art.has(n); }

    /** What a card, a row or a tile stands on: the menu's thin frame, with the curls at its corners and a glow when it is the one that counts */
    private android.graphics.drawable.Drawable card(boolean hot) {
        if (!arted("BtnThinBase_00", "BtnThinBase_01", "BtnThinBase_02", "BtnThinBase_04")) return hot ? box(GOLD_CARD, 0x8CE7B95C, 1, 16) : box(CARD, CARD_LINE, 1, 16);
        android.graphics.Rect r = new android.graphics.Rect(18, 16, 471, 117), cut = new android.graphics.Rect(34, 34, 34, 34); float per = uiScale * 0.5f;
        return hot ? new OotArt.Frame(r, cut, per, art.get("BtnThinBase_00"), 0xF2472F17, art.get("BtnThinBase_01"), 0x3CFFD27A, art.get("BtnThinBase_02"), 0xFFE7B95C)
                   : new OotArt.Frame(r, cut, per, art.get("BtnThinBase_00"), 0xE03A2817, art.get("BtnThinBase_04"), 0x80A07A46);
    }
    /** What a button, a chip or a tag stands on: the game's plate with pointed ends */
    private android.graphics.drawable.Drawable plate(int fill, int line, float radius) {
        if (!arted("NumBaseMiniGame_00", "NumBaseMiniGameDeco_00")) return box(fill, line, 1, radius);
        int l = line == 0 ? 0 : 0xFF000000 | line;
        return new OotArt.Frame(new android.graphics.Rect(1, 1, 279, 79), new android.graphics.Rect(44, 39, 44, 39), 0, art.get("NumBaseMiniGame_00"), fill, art.get("NumBaseMiniGameDeco_00"), l);
    }
    private static final int PLATE = 0xF0301F12, PLATE_ON = 0xFFE7B95C, PLATE_LINE = 0xFFB08A50, INK = 0xFF2A1708;

    /** One of the game's icons in a view of its own, or the companion's drawing of the same thing */
    private View pic(Context ctx, String name, int glyph, int color) { return arted(name) ? new PicView(ctx, art.get(name), 0) : icon(ctx, glyph, color); }
    private View pic(Context ctx, String name, int glyph, int color, int tint) { return arted(name) ? new PicView(ctx, art.get(name), tint) : icon(ctx, glyph, color); }

    static final class PicView extends View {
        private final Bitmap b; private final Paint p = new Paint(Paint.FILTER_BITMAP_FLAG);
        PicView(Context c, Bitmap b, int tint) { super(c); this.b = b; if (tint != 0) p.setColorFilter(OotArt.tint(tint)); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onDraw(Canvas c) {
            float k = Math.min(getWidth() / (float) b.getWidth(), getHeight() / (float) b.getHeight()), w = b.getWidth() * k, h = b.getHeight() * k, x = (getWidth() - w) / 2, y = (getHeight() - h) / 2;
            c.drawBitmap(b, null, new RectF(x, y, x + w, y + h), p);
        }
    }
    private static String kindPic(int kind) { return kind == CompanionData.KIND_SKULLTULA ? "MapIconCollectSkullSign_00" : kind == CompanionData.KIND_HEART ? "MapIconCollectHeartPiece_00" : kind == CompanionData.KIND_BEAN ? "MapIconMagicBean_00" : "MapIconTreasure_00"; }

    /** The hearts as the game shows them, ten a row; a quarter is a quarter turn of the heart */
    final class HeartsView extends View {
        private int life = -1, max; private final Paint p = new Paint(Paint.FILTER_BITMAP_FLAG); private final Path q = new Path(); private final float size;
        HeartsView(Context c, float size) { super(c); this.size = size; }
        void set(int l, int m) { if (l == life && m == max) return; boolean lay = (m + 3) / 4 != (max + 3) / 4; life = l; max = m; setContentDescription(m <= 0 ? null : (l / 4) + (l % 4 != 0 ? "\u00BD" : "") + " of " + (m / 4) + " hearts"); if (lay) requestLayout(); invalidate(); }
        @Override protected void onMeasure(int w, int h) { int n = Math.min(20, Math.max(1, (max + 3) / 4)), s = mp(size); setMeasuredDimension(Math.min(10, n) * s, (n + 9) / 10 * Math.round(s * 0.92f)); }
        @Override protected void onDraw(Canvas c) {
            if (max <= 0) return; Bitmap full = art.get("HeartW_00_ASTC4x4"), rim = art.get("HeartFrame_00"), base = art.get("HeartBase_00"); int n = Math.min(20, (max + 3) / 4); float s = mp(size), r = s * 0.46f;
            for (int i = 0; i < n; i++) {
                float x = (i % 10 + 0.5f) * s, y = (i / 10 + 0.5f) * s * 0.92f; p.setColorFilter(OotArt.tint(0xFF33241A)); p.setAlpha(230); OotArt.put(c, base, x, y, r, 0, p); p.setColorFilter(null); p.setAlpha(255);
                int f = Math.max(0, Math.min(4, life - 4 * i));
                if (f > 0) { c.save(); if (f < 4) { q.reset(); q.moveTo(x, y); q.arcTo(new RectF(x - 2 * r, y - 2 * r, x + 2 * r, y + 2 * r), -90, -90 * f, false); q.close(); c.clipPath(q); } OotArt.put(c, full, x, y, r, 0, p); c.restore(); }
                OotArt.put(c, rim, x, y, r, 0, p);
            }
        }
    }

    private GradientDrawable box(int fill, int stroke, float strokeW, float radius) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(fill);
        g.setCornerRadius(mp(radius));
        if (stroke != 0) g.setStroke(Math.max(1, mp(strokeW)), stroke);
        return g;
    }

    private LinearLayout row(Context ctx, float gap) {
        LinearLayout r = new LinearLayout(ctx);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setTag(gap);
        return r;
    }

    private LinearLayout col(Context ctx) {
        LinearLayout c = new LinearLayout(ctx);
        c.setOrientation(LinearLayout.VERTICAL);
        return c;
    }

    private void add(LinearLayout parent, View v, int w, int h, float weight, float gapBefore) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(w, h, weight);
        if (parent.getChildCount() > 0 && gapBefore > 0) {
            if (parent.getOrientation() == LinearLayout.HORIZONTAL) lp.leftMargin = mp(gapBefore);
            else lp.topMargin = mp(gapBefore);
        }
        parent.addView(v, lp);
    }

    private static final int WC = LayoutParams.WRAP_CONTENT, MP = LayoutParams.MATCH_PARENT;

    private IconView icon(Context ctx, int glyph, int color) { return new IconView(ctx, glyph, color); }

    private View pill(Context ctx, String text, int fg, int bg, int stroke) {
        TextView t = label(ctx, text, 12, fg, true);
        t.setPadding(mp(9), mp(4), mp(9), mp(4));
        t.setBackground(plate(bg, stroke, 999));
        return t;
    }

    // ---- dock ----
    private static final String[] DOCK = {"LocalMapPic_02", "MapIconPlayer_01", "MapIconCollectSkullSignCheck_00", "OcarinaMelodyIcon_00", "HUDNaviIcon_Body_00"};
    private View buildDock(Context ctx) {
        LinearLayout dock = row(ctx, 4);
        if (arted("SystemHeader_00")) dock.setBackground(new OotArt.Fill(art.get("SystemHeader_00"), new android.graphics.Rect(0, 0, 1280, 59), 0xFFD8C8B8, false, true)); else dock.setBackgroundColor(0xFF20150D);
        dock.setPadding(mp(8), mp(6), mp(8), mp(8));
        String[] names = {"Map", "This area", "Checklist", "Songs", "Journal"};
        int[] glyphs = {IconView.MAP, IconView.PIN, IconView.LIST, IconView.MUSIC, IconView.BOOK};
        for (int i = 0; i < 5; i++) {
            final int idx = i;
            LinearLayout b = col(ctx);
            b.setGravity(Gravity.CENTER_HORIZONTAL);
            b.setOnClickListener(v -> { if (idx == PAGE_AREA) { areaPageRid = null; areaFocusKind = -1; } showPage(idx); });
            b.setContentDescription(names[i]);
            View bar = new View(ctx);
            b.addView(bar, new LinearLayout.LayoutParams(mp(28), mp(3)));
            boolean own = arted(DOCK[i]); View ic = pic(ctx, DOCK[i], glyphs[i], MUTED_HI, i == PAGE_SONGS ? 0xFFFFD878 : 0);
            LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(mp(own ? 34 : 22), mp(own ? 30 : 22));
            ilp.topMargin = mp(own ? 1 : 7);
            b.addView(ic, ilp);
            TextView lb = label(ctx, names[i], own ? 13 : 12, MUTED_HI, true); if (own) most(lb, 13, 1.4f);
            LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(WC, WC);
            llp.topMargin = mp(own ? 3 : 5);
            b.addView(lb, llp);
            add(dock, b, 0, MP, 1f, 4);
            dockBtns[i] = b; dockIcons[i] = ic; dockLabels[i] = lb; dockBars[i] = bar;
        }
        View line = new View(ctx);
        line.setBackgroundColor(0xFF6B4F2B);
        FrameLayout wrap = new FrameLayout(ctx);
        wrap.addView(dock, new LayoutParams(MP, MP));
        wrap.addView(line, new LayoutParams(MP, Math.max(1, mp(0.5f))));
        return wrap;
    }

    private void showPage(int p) {
        page = p; startOverAsked = 0; played = ""; playedWrong = false;
        for (int i = 0; i < 5; i++) {
            boolean on = i == p;
            boolean own = dockIcons[i] instanceof PicView;
            dockBtns[i].setBackground(!on ? null : arted("MenuHeaderSelect_01") ? new OotArt.Frame(new android.graphics.Rect(20, 30, 340, 138), new android.graphics.Rect(40, 20, 40, 50), uiScale * 0.5f, art.get("MenuHeaderSelect_01"), 0xFFFFC878) : box(0x1FE5BD57, 0, 0, 14));
            if (own) dockIcons[i].setAlpha(on ? 1f : 0.72f); else ((IconView) dockIcons[i]).setColor(on ? GOLD_HI : MUTED_HI);
            dockLabels[i].setTextColor(on ? own ? 0xFFFFF6DF : GOLD_HI : MUTED_HI);
            dockBars[i].setBackground(on && !own ? box(ACCENT_GOLD, 0, 0, 2) : null);
            dockBtns[i].setSelected(on);
        }
        mapPage.setVisibility(p == PAGE_MAP ? View.VISIBLE : View.GONE);
        areaPage.setVisibility(p == PAGE_AREA ? View.VISIBLE : View.GONE);
        checkPage.setVisibility(p == PAGE_CHECK ? View.VISIBLE : View.GONE);
        songsPage.setVisibility(p == PAGE_SONGS ? View.VISIBLE : View.GONE);
        journalPage.setVisibility(p == PAGE_JOURNAL ? View.VISIBLE : View.GONE);
        // the poller runs at ~30 Hz for the map and slowly elsewhere; the old checklist tab id keeps updateLiveUi from rebuilding hidden views
        activeTab = (p == PAGE_MAP) ? TAB_RADAR : TAB_HEARTS;
        pageKey = "";
        refreshShell(true);
    }

    // ---- map page ----
    private FrameLayout buildMapPage(Context ctx) {
        FrameLayout f = new FrameLayout(ctx);
        radarView.chromeless = true;
        radarView.simpleStyle = simpleMap;
        radarView.bottomInset = mp(96);
        f.addView(radarView, new LayoutParams(MP, MP));

        LayoutParams lw = new LayoutParams(MP, MP);
        lw.setMargins(mp(12), mp(art != null ? 130 : 140), mp(12), mp(100)); if (art != null) rebuildLostWoodsRoutes();
        f.addView(lostWoodsCard, lw);

        // top bar
        LinearLayout tb = row(ctx, 10);
        final boolean own = arted("SystemHeader_00", "HeartW_00_ASTC4x4", "HeartFrame_00", "HeartBase_00", "Nt_RupeeIconNew_00");
        tb.setPadding(mp(14), mp(8), mp(own ? 14 : 10), mp(8));
        if (own) { tb.setBackground(new OotArt.Fill(art.get("SystemHeader_00"), new android.graphics.Rect(0, 0, 1280, 59), -1, false, false)); tb.setMinimumHeight(mp(66)); } else tb.setBackground(box(0xF0241810, GOLD_LINE, 1, 18));
        LinearLayout tcol = col(ctx);
        if (!own) tcol.addView(label(ctx, "YOU ARE IN", 11, GOLD_DIM, true));
        tbArea = serif(ctx, "Hyrule", own ? 30 : 26); if (own) { most(tbArea, 30, 1.3f); tbArea.setTextColor(0xFFFFF3D6); tbArea.setShadowLayer(mp(3), 0, mp(1), 0xCC1A0E05); }
        LinearLayout.LayoutParams alp = new LinearLayout.LayoutParams(WC, WC);
        alp.topMargin = own ? 0 : mp(3);
        tcol.addView(tbArea, alp);
        add(tb, tcol, 0, WC, 1f, 0);
        tbAge = label(ctx, "Adult", 13, TEXT_MAIN, true);
        tbAge.setPadding(mp(11), mp(7), mp(11), mp(7));
        tbAge.setBackground(plate(0xFF3A2A1A, art != null ? PLATE_LINE : 0, 999));
        tbAge.setOnClickListener(v -> { toggleTimeline(); refreshShell(true); });
        add(tb, tbAge, WC, WC, 0, 10);
        LinearLayout stats = col(ctx);
        stats.setGravity(Gravity.END);
        stats.setPadding(mp(10), 0, 0, 0);
        LinearLayout hr = row(ctx, 5);
        tbHearts = label(ctx, "\u2014", 14, TEXT_MAIN, true); hearts = own ? new HeartsView(ctx, 17) : null;
        if (own) hr.addView(hearts); else { hr.addView(icon(ctx, IconView.HEART, ACCENT_HEART), new LinearLayout.LayoutParams(mp(14), mp(14))); add(hr, tbHearts, WC, WC, 0, 5); }
        LinearLayout rr = row(ctx, 5);
        rr.addView(pic(ctx, "Nt_RupeeIconNew_00", IconView.RUPEE, ACCENT_DONE), new LinearLayout.LayoutParams(mp(own ? 14 : 13), mp(own ? 20 : 14)));
        tbRupees = label(ctx, "\u2014", own ? 17 : 14, TEXT_MAIN, true);
        add(rr, tbRupees, WC, WC, 0, 5);
        stats.addView(hr, new LinearLayout.LayoutParams(WC, WC));   // (its default would be as wide as the rupees below)
        LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(WC, WC);
        rlp.topMargin = mp(4);
        stats.addView(rr, rlp);
        add(tb, stats, WC, WC, 0, 10);
        LayoutParams tlp = new LayoutParams(MP, WC);
        if (!own) tlp.setMargins(mp(12), mp(12), mp(12), 0);
        f.addView(tb, tlp); final int under = mp(own ? 78 : 92);

        // style switch (+ Lost Woods guide switch)
        LinearLayout sw = row(ctx, 6);
        LinearLayout seg = row(ctx, 4);
        seg.setPadding(mp(4), mp(4), mp(4), mp(4));
        seg.setBackground(plate(0xF0241810, PLATE_LINE, 999));
        styleGameBtn = label(ctx, "Game map", 13, TEXT_MAIN, true);
        styleSimpleBtn = label(ctx, "Simple", 13, TEXT_MAIN, true);
        for (TextView b : new TextView[]{styleGameBtn, styleSimpleBtn}) {
            b.setGravity(Gravity.CENTER);
            b.setPadding(mp(14), 0, mp(14), 0);
            add(seg, b, WC, mp(36), 0, 4);
        }
        styleGameBtn.setOnClickListener(v -> setSimpleMap(false));
        styleSimpleBtn.setOnClickListener(v -> setSimpleMap(true));
        sw.addView(seg);
        ts(lostWoodsToggleBtn, 13);
        lostWoodsToggleBtn.setGravity(Gravity.CENTER); lostWoodsToggleBtn.setIncludeFontPadding(false); if (art != null) lostWoodsToggleBtn.setTextColor(TEXT_MAIN);
        lostWoodsToggleBtn.setPadding(mp(art != null ? 20 : 14), 0, mp(art != null ? 20 : 14), 0);
        lostWoodsToggleBtn.setBackground(plate(0xF0241810, art != null ? PLATE_LINE : 0x663FD48E, 999)); if (art != null && art.bold != null) lostWoodsToggleBtn.setTypeface(art.bold);
        add(sw, lostWoodsToggleBtn, WC, mp(44), 0, 8);
        fogBtn = label(ctx, "Whole map", 13, TEXT_MAIN, true);
        fogBtn.setGravity(Gravity.CENTER);
        fogBtn.setPadding(mp(14), 0, mp(14), 0);
        fogBtn.setBackground(plate(0xF0241810, PLATE_LINE, 999)); if (art != null) fogBtn.setPadding(mp(20), 0, mp(20), 0);
        fogBtn.setVisibility(View.GONE);
        fogBtn.setOnClickListener(v -> { String at = activeLiveRegionId(); guide.wholeMap(at, !guide.mapWhole(at)); keepGuide(); radarView.invalidate(); refreshShell(true); });
        add(sw, fogBtn, WC, mp(44), 0, 8);
        // text size: A- / Aa nnn% / A+ (the player's text size for every page, kept between runs)
        LinearLayout tz = row(ctx, 2);
        tz.setPadding(mp(4), mp(4), mp(4), mp(4));
        tz.setBackground(plate(0xF0241810, PLATE_LINE, 999)); if (art != null) tz.setPadding(mp(9), mp(4), mp(9), mp(4));
        TextView tMinus = label(ctx, "A\u2212", 13, TEXT_MAIN, true), tPlus = label(ctx, "A+", 16, TEXT_MAIN, true);
        textSizeBtn = label(ctx, textScaleLabel(), 12, GOLD_HI, true);
        tMinus.setContentDescription("Smaller text"); tPlus.setContentDescription("Larger text"); textSizeBtn.setContentDescription("Text size");
        for (TextView b : new TextView[]{tMinus, textSizeBtn, tPlus}) { b.setGravity(Gravity.CENTER); b.setPadding(mp(10), 0, mp(10), 0); add(tz, b, WC, mp(36), 0, 2); }
        tMinus.setOnClickListener(v -> stepTextScale(-1));
        tPlus.setOnClickListener(v -> stepTextScale(1));
        textSizeBtn.setOnClickListener(v -> { int i = 0; for (int k = 0; k < TEXT_SCALES.length; k++) if (Math.abs(TEXT_SCALES[k] - textScale) < 0.01f) i = k; setTextScale(TEXT_SCALES[(i + 1) % TEXT_SCALES.length]); });
        add(sw, tz, WC, WC, 0, 8);
        LayoutParams slp = new LayoutParams(WC, WC);
        slp.setMargins(mp(12), under, 0, 0);
        f.addView(sw, slp);

        // zoom column
        LinearLayout zc = col(ctx); zoomCol = zc;
        int[] zg = {IconView.PLUS, IconView.MINUS, IconView.TARGET};
        String[] zn = {"Zoom in", "Zoom out", "Follow Link"};
        for (int i = 0; i < 3; i++) {
            final int zi = i;
            FrameLayout b = new FrameLayout(ctx);
            b.setContentDescription(zn[i]);
            android.graphics.Rect disc = new android.graphics.Rect(8, 9, 153, 153), third = new android.graphics.Rect(72, 72, 72, 72);
            b.setBackground(arted("OcarinaMelodyBase_00", "OcarinaMelodyBgOutline_00") ? new OotArt.Frame(disc, third, 0, art.get("OcarinaMelodyBase_00"), i == 2 ? 0xF5523818 : 0xF0301F12, art.get("OcarinaMelodyBgOutline_00"), i == 2 ? 0xFFF6D78B : PLATE_LINE)
                    : i == 2 ? box(0xFF2A220D, 0xB3E5BD57, 1, 14) : box(0xF0241810, 0xFF6B4F2B, 1, 14));
            LayoutParams ilp = new LayoutParams(mp(20), mp(20), Gravity.CENTER);
            b.addView(icon(ctx, zg[i], i == 2 ? GOLD_HI : TEXT_MAIN), ilp);
            b.setOnClickListener(v -> {
                if (zi == 0) radarView.zoomBy(1.45f);
                else if (zi == 1) radarView.zoomBy(1f / 1.45f);
                else { returnToLiveNav(); radarView.followLink(); }
            });
            add(zc, b, mp(48), mp(48), 0, 8);
        }
        LayoutParams zlp = new LayoutParams(WC, WC, Gravity.TOP | Gravity.END);
        zlp.setMargins(0, under, mp(12), 0);
        f.addView(zc, zlp);

        // nearest card
        nearestCard = row(ctx, 12);
        nearestCard.setPadding(mp(14), mp(12), mp(14), mp(12));
        final boolean msg = arted("MessageWindowCommonBase_00", "MessageWindowCommonDeco_00");   // (the game's own message box, with its curls at both ends)
        if (msg) { nearestCard.setBackground(new OotArt.Frame(new android.graphics.Rect(30, 37, 1436, 363), new android.graphics.Rect(240, 163, 240, 163), 0, art.get("MessageWindowCommonBase_00"), 0xF21E130B, art.get("MessageWindowCommonDeco_00"), 0xFFE0BC74)); nearestCard.setPadding(mp(38), mp(12), mp(34), mp(12)); }
        else nearestCard.setBackground(box(0xF5241810, 0x80E5BD57, 1, 18));
        nearestCard.setOnClickListener(v -> { areaPageRid = null; areaFocusKind = -1; showPage(PAGE_AREA); });
        FrameLayout tile = new FrameLayout(ctx);
        if (art == null) tile.setBackground(box(0xFF2A220D, 0, 0, 12));
        nearestIcon = icon(ctx, IconView.SKULL, GOLD_HI);
        tile.addView(nearestIcon, new LayoutParams(mp(22), mp(22), Gravity.CENTER)); nearestPic = null;
        if (arted("LocalMapPic_02")) { nearestIcon.setVisibility(View.GONE); nearestPic = new android.widget.ImageView(ctx); nearestPic.setScaleType(android.widget.ImageView.ScaleType.FIT_CENTER); nearestPic.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); tile.addView(nearestPic, new LayoutParams(mp(44), mp(44), Gravity.CENTER)); }
        nearestCard.addView(tile, new LinearLayout.LayoutParams(mp(44), mp(44)));
        LinearLayout nc = col(ctx);
        nearestKicker = label(ctx, "Nearest", 12, ACCENT_GOLD, true);
        nearestTitle = label(ctx, "", 16, TEXT_MAIN, true);
        nearestTitle.setSingleLine(true);
        nearestTitle.setEllipsize(TextUtils.TruncateAt.END);
        nc.addView(nearestKicker);
        LinearLayout.LayoutParams ntl = new LinearLayout.LayoutParams(WC, WC);
        ntl.topMargin = mp(4);
        nc.addView(nearestTitle, ntl);
        add(nearestCard, nc, 0, WC, 1f, 12);
        LinearLayout dc = col(ctx);
        dc.setGravity(Gravity.END);
        nearestDist = label(ctx, "", 16, TEXT_MAIN, true);
        nearestDir = label(ctx, "", 12, 0xFFE6D2AA, false);
        add(dc, nearestDist, WC, WC, 0, 0);
        LinearLayout.LayoutParams ndl = new LinearLayout.LayoutParams(WC, WC);
        ndl.topMargin = mp(4);
        dc.addView(nearestDir, ndl);
        add(nearestCard, dc, WC, WC, 0, 10);
        add(nearestCard, icon(ctx, IconView.CHEVRON_RIGHT, GOLD_DIM), mp(16), mp(16), 0, 8);
        LayoutParams nlp = new LayoutParams(MP, WC, Gravity.BOTTOM);
        nlp.setMargins(mp(12), 0, mp(12), mp(12));
        f.addView(nearestCard, nlp);
        updateStyleButtons();
        return f;
    }

    /** A map pin's callout tapped: its area's page, that kind's items first and the first one open. */
    void openPinNotes(RomfsPin p) {
        int kind = p.kind == 'S' ? CompanionData.KIND_SKULLTULA : p.kind == 'H' ? CompanionData.KIND_HEART : (p.kind == 'F' || p.kind == 'U') ? CompanionData.KIND_UPGRADE : -1;
        areaPageRid = activeLiveRegionId().equals(liveRegionId) ? null : activeLiveRegionId();
        areaFocusKind = kind;
        expandedItemId = null;
        for (CompanionData.Item it : areaItems(activeLiveRegionId())) if (it.kind == kind && (p.done == 1) == isDone(it.id)) { expandedItemId = it.id; break; }
        showPage(PAGE_AREA);
    }

    private void setSimpleMap(boolean s) {
        simpleMap = s;
        prefs.edit().putBoolean("map_style_simple", s).apply();
        radarView.simpleStyle = s;
        radarView.invalidate();
        updateStyleButtons();
    }

    private void updateStyleButtons() {
        TextView on = simpleMap ? styleSimpleBtn : styleGameBtn, off = simpleMap ? styleGameBtn : styleSimpleBtn;
        on.setBackground(plate(ACCENT_GOLD, art != null ? 0xFFFFF0C8 : 0, 999));
        on.setTextColor(0xFF16120A);
        off.setBackground(null);
        off.setTextColor(0xFFE6D2AA);
    }

    /** The nearest remaining pin of the area Link is in (needs the area's exact projection), or null. */
    private RomfsPin nearestPin(float[] out) {
        String rid = activeLiveRegionId();
        if (!livePosOk || !mapProjOk || rid == null || !rid.equals(liveRegionId) || !guide.pinsOpen(rid)) return null;
        String banc = regionToRomfsBanc(rid, adultTimeline);
        if (banc == null || !banc.equals(romfsPinsBanc)) return null;
        RomfsPin best = null; float bestD = Float.MAX_VALUE;
        for (int i = 0; i < romfsPins.size(); i++) {
            RomfsPin p = romfsPins.get(i);
            if (p.done == 1 || !(p.kind == 'S' || p.kind == 'H' || p.kind == 'F' || p.kind == 'U')) continue;
            float wx = mapProjCx + (p.u - 0.5f) * mapProjW, wz = mapProjCz + (p.v - 0.5f) * mapProjH;
            float d = (float) Math.hypot(wx - liveX, wz - liveZ);
            if (d < bestD) { bestD = d; best = p; out[0] = d; out[1] = (float) ((Math.toDegrees(Math.atan2(wx - liveX, -(wz - liveZ))) % 360.0 + 360.0) % 360.0); }
        }
        return best;
    }

    private static final String[] DIR_WORDS = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};

    /** Link is in an area the companion has no map for (a Great Fairy's fountain, a house): the map says so instead of showing the last area's. */
    boolean liveNoMap() { return followLiveArea && liveRegionId == null && !liveAreaRaw.isEmpty(); }

    /** Only when it changed: this runs with every poll, and a text or a picture set again lays the page out again */
    private static void say(TextView t, String s) { if (!s.contentEquals(t.getText())) t.setText(s); }
    private void show(String name) { if (name.equals(nearestPic.getTag())) return; nearestPic.setTag(name); nearestPic.setImageBitmap(art.get(name)); }

    private void refreshMapChrome() {
        String rid = activeLiveRegionId(); wantFloor();
        CompanionData.Region r = liveNoMap() ? null : CompanionData.regionById(rid);
        say(tbArea, r != null ? guide.name(r) : (liveAreaRaw.isEmpty() ? "Waiting for the game" : CompanionData.formatAreaLabel(liveAreaRaw)));
        say(tbAge, adultTimeline ? "Adult" : "Child");
        tbAge.setVisibility(guide.adult() ? View.VISIBLE : View.GONE);   // (nobody is a "child" until there is something else to be)
        boolean dungeonMap = r != null && r.dungeon && r.romfsMap(true) != null && guide.level != OotGuide.FULL && !simpleMap;
        fogBtn.setVisibility(dungeonMap ? View.VISIBLE : View.GONE);
        if (dungeonMap) say(fogBtn, guide.mapWhole(rid) ? (guide.level == OotGuide.BLIND ? "Hide the rest" : "Dim the rest") : "Whole map");
        nearestCard.setVisibility(guide.level == OotGuide.BLIND ? View.GONE : View.VISIBLE);
        if (liveOk && liveMaxLife > 0) {
            say(tbHearts, String.valueOf(liveLife / 4) + (liveLife % 4 != 0 ? "\u00BD" : "")); if (hearts != null) hearts.set(liveLife, liveMaxLife);
            say(tbRupees, String.valueOf(liveRupees));
        } else { say(tbHearts, "\u2014"); say(tbRupees, "\u2014"); }

        float[] dd = new float[2];
        RomfsPin p = liveNoMap() ? null : nearestPin(dd);
        String key;
        if (p != null) {
            int kind = p.kind == 'S' ? 0 : p.kind == 'H' ? 1 : 2;
            nearestIcon.setGlyph(kind == 0 ? IconView.SKULL : kind == 1 ? IconView.HEART : IconView.STAR);
            nearestIcon.setColor(kind == 0 ? GOLD_HI : kind == 1 ? ACCENT_HEART : ACCENT_UPG); if (nearestPic != null) show(OotArt.icon(p.kind, p.icon, false));
            say(nearestKicker, "Nearest");
            say(nearestTitle, romfsPinLabel(p, rid));
            say(nearestDist, Math.round(dd[0]) + " m");
            say(nearestDir, DIR_WORDS[(int) Math.round(dd[1] / 45.0) % 8]);
            key = "p";
        } else {
            int left = 0;
            for (CompanionData.Item it : areaItems(rid)) if (!isDone(it.id)) left++;
            nearestIcon.setGlyph(IconView.PIN); if (nearestPic != null) show("LocalMapPic_02");
            nearestIcon.setColor(GOLD_HI);
            say(nearestKicker, r != null ? guide.name(r) : (liveNoMap() ? "No map for this area" : "This area"));
            say(nearestTitle, liveNoMap() ? "The map comes back outside" : left == 0 ? (guide.holdsBack(rid, this::isDone) ? "Nothing more here for now" : "Everything here is found") : (left + (left == 1 ? " thing" : " things") + " left to find here"));
            say(nearestDist, "");
            say(nearestDir, "Open");
            key = "a";
        }
        nearestDist.setVisibility(key.equals("p") ? View.VISIBLE : View.GONE);
    }

    private java.util.ArrayList<CompanionData.Item> areaItems(String rid) {
        java.util.ArrayList<CompanionData.Item> out = new java.util.ArrayList<>();
        if (rid == null) return out;
        for (CompanionData.Item[] arr : new CompanionData.Item[][]{CompanionData.SKULLTULAS, CompanionData.HEART_PIECES, CompanionData.UPGRADES, CompanionData.BEANS})
            for (CompanionData.Item it : arr) if (rid.equals(it.regionId) && guide.shows(it, isDone(it.id))) out.add(it);
        return out;
    }

    /** Called from updateLiveUi (each poll) and on page changes: the map chrome every time, a page only when what it shows changed. */
    private void refreshShell(boolean force) {
        if (shell == null) return;
        if (page == PAGE_MAP) { refreshMapChrome(); return; }
        String key = page + "|" + activeLiveRegionId() + "|" + areaPageRid + "|" + areaFocusKind + "|" + adultTimeline + "|" + liveSk + "|" + liveMaxLife + "|" + liveRupees
                + "|" + liveMagic + "|" + liveBmb + "|" + doneSignature();
        if (!force && key.equals(pageKey)) return;
        pageKey = key;
        if (page == PAGE_AREA) rebuildAreaPage();
        else if (page == PAGE_CHECK) rebuildChecklistPage();
        else if (page == PAGE_SONGS) rebuildSongsPage();
        else rebuildJournalPage();
    }

    private String doneSignature() {
        int h = 17;
        for (java.util.Map.Entry<String, ?> e : prefs.getAll().entrySet()) if (e.getKey().startsWith(titleKey) && Boolean.TRUE.equals(e.getValue())) h = h * 31 + e.getKey().hashCode();
        return Integer.toHexString(h) + "v" + guide.version + startOverAsked + played + (fullGuideMode ? "f" : "h") + checkKind + activeFilter + expandedItemId + openRegions.hashCode() + warpsOpen + prefs.getString("featured_song", "");
    }

    // ---- page frame ----
    private LinearLayout pageFrame(LinearLayout pageView, String kicker, String title, String big, String small, View rightView, int pattern) {
        Context ctx = getContext();
        pageView.removeAllViews();
        if (arted("MenuHeader_00", "LocationDecoLine_00", "MenuArrow_00") && art.title != null) return artFrame(pageView, title, big, small, rightView);
        FrameLayout hdr = new FrameLayout(ctx);
        hdr.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[]{0xFF33230F, 0xFF1F150D}));
        hdr.addView(new HeaderArt(ctx, pattern), new LayoutParams(MP, MP));
        LinearLayout hr = row(ctx, 14);
        hr.setPadding(mp(16), 0, mp(16), 0);
        FrameLayout back = new FrameLayout(ctx);
        back.setContentDescription("Back to the map");
        back.setBackground(box(0x99241810, GOLD_LINE, 1, 14));
        back.addView(icon(ctx, IconView.BACK, GOLD_HI), new LayoutParams(mp(20), mp(20), Gravity.CENTER));
        back.setOnClickListener(v -> showPage(PAGE_MAP));
        hr.addView(back, new LinearLayout.LayoutParams(mp(48), mp(48)));
        LinearLayout tc = col(ctx);
        tc.addView(label(ctx, kicker.toUpperCase(Locale.US), 12, GOLD_DIM, true));
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(WC, WC);
        tlp.topMargin = mp(5);
        tc.addView(serif(ctx, title, 32), tlp);
        add(hr, tc, 0, WC, 1f, 14);
        if (rightView != null) add(hr, rightView, mp(60), mp(60), 0, 10);
        else if (big != null) {
            LinearLayout rc = col(ctx);
            rc.setGravity(Gravity.END);
            add(rc, label(ctx, big, 22, TEXT_MAIN, true), WC, WC, 0, 0);
            LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(WC, WC);
            slp.topMargin = mp(4);
            rc.addView(label(ctx, small, 12, MUTED_HI, false), slp);
            add(hr, rc, WC, WC, 0, 10);
        }
        hdr.addView(hr, new LayoutParams(MP, MP));
        View rule = new View(ctx);
        rule.setBackgroundColor(GOLD_LINE);
        hdr.addView(rule, new LayoutParams(MP, Math.max(1, mp(0.5f)), Gravity.BOTTOM));
        pageView.addView(hdr, new LinearLayout.LayoutParams(MP, mp(96)));
        ScrollView sv = new ScrollView(ctx);
        sv.setVerticalScrollBarEnabled(false);
        sv.setFillViewport(true);
        LinearLayout body = col(ctx);
        body.setPadding(mp(16), mp(12), mp(16), mp(16));
        sv.addView(body, new LayoutParams(MP, WC));
        pageView.addView(sv, new LinearLayout.LayoutParams(MP, 0, 1f));
        return body;
    }

    private LinearLayout artFrame(LinearLayout pageView, String title, String big, String small, View rightView) {
        Context ctx = getContext(); FrameLayout all = new FrameLayout(ctx); pageView.addView(all, new LinearLayout.LayoutParams(MP, MP)); final int high = mp(98);
        ScrollView sv = new ScrollView(ctx); sv.setVerticalScrollBarEnabled(false); sv.setFillViewport(true); sv.setClipToPadding(true);
        LinearLayout body = col(ctx); body.setPadding(mp(16), mp(8), mp(16), mp(18)); sv.addView(body, new LayoutParams(MP, WC)); LayoutParams blp = new LayoutParams(MP, MP); blp.topMargin = high - mp(4); all.addView(sv, blp);
        FrameLayout hdr = new FrameLayout(ctx); View arch = new View(ctx); arch.setBackground(new OotArt.Fill(art.get("MenuHeader_00"), new android.graphics.Rect(0, 0, 1280, 141), -1, false, false)); hdr.addView(arch, new LayoutParams(MP, high));
        TextView t = most(serif(ctx, title, 29), 29, 1.2f); t.setTextColor(0xFFFFF3D6); t.setShadowLayer(mp(3), 0, mp(1), 0xCC1A0E05); t.setGravity(Gravity.CENTER); t.setPadding(mp(70), 0, mp(70), 0); LayoutParams tlp = new LayoutParams(MP, WC); tlp.topMargin = mp(6); hdr.addView(t, tlp);
        if (big != null && !big.isEmpty()) {
            LinearLayout r = row(ctx, 8); r.setGravity(Gravity.CENTER); View l = new DecoLine(ctx, false), q = new DecoLine(ctx, true); r.addView(l, new LinearLayout.LayoutParams(mp(66), mp(20)));
            add(r, most(label(ctx, big, 21, GOLD_HI, true), 21, 1.5f), WC, WC, 0, 8); add(r, most(label(ctx, small, 15, 0xFFEBDCBB, false), 15, 1.5f), WC, WC, 0, 7); add(r, q, mp(66), mp(20), 0, 8);
            LayoutParams rlp = new LayoutParams(MP, WC, Gravity.BOTTOM); rlp.bottomMargin = mp(9); hdr.addView(r, rlp);
        }
        FrameLayout back = new FrameLayout(ctx); back.setContentDescription("Back to the map"); back.addView(new PicView(ctx, art.get("MenuArrow_00"), 0xFFFFE9BC), new LayoutParams(mp(26), mp(26), Gravity.CENTER)); back.setOnClickListener(v -> showPage(PAGE_MAP));
        LayoutParams klp = new LayoutParams(mp(56), mp(52)); klp.leftMargin = mp(6); klp.topMargin = mp(1); hdr.addView(back, klp);
        if (rightView != null) { LayoutParams rlp = new LayoutParams(mp(54), mp(54), Gravity.TOP | Gravity.END); rlp.rightMargin = mp(12); rlp.topMargin = mp(4); hdr.addView(rightView, rlp); }
        all.addView(hdr, new LayoutParams(MP, high)); return body;
    }
    /** The game's curl with a line running out of it, beside a place's name */
    final class DecoLine extends View {
        private final boolean right; private final Paint p = new Paint(Paint.FILTER_BITMAP_FLAG);
        DecoLine(Context c, boolean right) { super(c); this.right = right; p.setColorFilter(OotArt.tint(0xFFD6AE62)); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onDraw(Canvas c) { c.save(); if (right) c.scale(-1, 1, getWidth() / 2f, 0); c.drawBitmap(art.get("LocationDecoLine_00"), new android.graphics.Rect(16, 12, 266, 53), new RectF(0, 0, getWidth(), getHeight()), p); c.restore(); }
    }

    private View sectionTitle(Context ctx, String s) {
        if (!arted("SystemLine_02") || art.title == null) return label(ctx, s, 15, TEXT_MAIN, true);
        LinearLayout r = row(ctx, 10); TextView t = serif(ctx, s, 20); t.setTextColor(GOLD_HI); r.addView(t); View l = new View(ctx);
        l.setBackground(new OotArt.Frame(new android.graphics.Rect(22, 8, 240, 35), new android.graphics.Rect(90, 13, 60, 13), 0, art.get("SystemLine_02"), 0xB0D6AE62)); add(r, l, 0, mp(16), 1f, 10); return r;
    }

    private View statTile(Context ctx, int glyph, int color, int bg, int line, int sub, String value, String name) {
        LinearLayout t = row(ctx, 10);
        t.setPadding(mp(12), mp(10), mp(12), mp(10));
        t.setBackground(art != null ? card(false) : box(bg, line, 1, 14));
        String own = kindPic(glyph == IconView.SKULL ? CompanionData.KIND_SKULLTULA : glyph == IconView.HEART ? CompanionData.KIND_HEART : glyph == IconView.LEAF ? CompanionData.KIND_BEAN : CompanionData.KIND_UPGRADE); int is = arted(own) ? 32 : 20;
        t.addView(pic(ctx, own, glyph, color), new LinearLayout.LayoutParams(mp(is), mp(is)));
        LinearLayout c = col(ctx);
        add(c, label(ctx, value, 18, TEXT_MAIN, true), WC, WC, 0, 0);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(WC, WC);
        lp.topMargin = mp(3);
        c.addView(label(ctx, name, 12, sub, false), lp);
        add(t, c, WC, WC, 0, 10);
        return t;
    }

    private int kindColor(int kind) { return kind == CompanionData.KIND_SKULLTULA ? ACCENT_GOLD : kind == CompanionData.KIND_HEART ? ACCENT_HEART : kind == CompanionData.KIND_BEAN ? ACCENT_BEAN : ACCENT_UPG; }
    private int kindGlyph(int kind) { return kind == CompanionData.KIND_SKULLTULA ? IconView.SKULL : kind == CompanionData.KIND_HEART ? IconView.HEART : kind == CompanionData.KIND_BEAN ? IconView.LEAF : IconView.STAR; }

    private View badge(Context ctx, String s, int fg, int bg) {
        TextView t = label(ctx, s, 12, fg, true);
        t.setPadding(mp(art != null ? 13 : 9), mp(3), mp(art != null ? 13 : 9), mp(3));
        t.setBackground(art != null ? plate(0xE624170D, (fg & 0xFFFFFF) | 0x90000000, 999) : box(bg, 0, 0, 999));
        return t;
    }

    // ---- This area ----
    private void rebuildAreaPage() {
        Context ctx = getContext();
        String rid = areaPageRid != null ? areaPageRid : activeLiveRegionId();
        CompanionData.Region r = CompanionData.regionById(rid);
        java.util.ArrayList<CompanionData.Item> items = areaItems(rid);
        int[] tot = new int[4], done = new int[4];   // (indexed by kind: skulltula, heart, upgrade, bean)
        int found = 0;
        for (CompanionData.Item it : items) { tot[it.kind]++; if (isDone(it.id)) { done[it.kind]++; found++; } }
        LinearLayout body = pageFrame(areaPage, areaPageRid != null ? "Area" : "This area", r != null ? guide.name(r) : "Hyrule",
                guide.level == OotGuide.BLIND ? String.valueOf(found) : found + " / " + items.size(), "found here", null, 0);
        boolean blind = guide.level == OotGuide.BLIND, play = guide.level == OotGuide.PLAY;

        LinearLayout tiles = row(ctx, 8);
        String[] names = {"Skulltulas", "Heart Pieces", "Upgrades", "Beans"};
        int[][] pal = {{GOLD_CARD, GOLD_LINE, 0xFFC9B78A}, {0xFF1F1216, 0xFF3E2229, 0xFFD9A3AE}, {0xFF1A1424, 0xFF33264A, 0xFFC3A8E6}, {0xFF17261A, 0xFF2A4424, 0xFFB5D9A3}};
        for (int k = 0; k < 4; k++) {
            if (tot[k] == 0) continue;
            add(tiles, statTile(ctx, kindGlyph(k), kindColor(k), pal[k][0], pal[k][1], pal[k][2], blind ? String.valueOf(done[k]) : done[k] + " / " + tot[k], names[k]), 0, WC, 1f, 8);
        }
        if (tiles.getChildCount() > 0) add(body, tiles, MP, WC, 0, 0);

        LinearLayout sh = row(ctx, 8);
        if (!blind) add(sh, sectionTitle(ctx, "Still to find here"), 0, WC, 1f, 0);
        if (play && rid != null && !guide.pinsOpen(rid) && found < items.size()) {
            TextView b = label(ctx, "Show on the map", 12, GOLD_HI, true);
            b.setGravity(Gravity.CENTER);
            b.setPadding(mp(14), 0, mp(14), 0);
            b.setBackground(plate(0xFF452F18, 0x80E7B95C, 999));
            b.setOnClickListener(v -> { guide.openPins(rid); keepGuide(); radarView.invalidate(); if (rid.equals(activeLiveRegionId())) showPage(PAGE_MAP); else refreshShell(true); });
            sh.addView(b, new LinearLayout.LayoutParams(WC, mp(36)));
        }
        LinearLayout seg = row(ctx, 0);
        seg.setPadding(mp(3), mp(3), mp(3), mp(3));
        seg.setBackground(art != null ? plate(PLATE, PLATE_LINE, 999) : box(CARD, 0, 0, 999));
        for (int i = 0; i < 2; i++) {
            boolean on = (i == 1) == fullGuideMode;
            TextView b = label(ctx, i == 0 ? "Hints" : "Full guide", art != null ? 14 : 12, on ? art != null ? INK : TEXT_MAIN : MUTED_HI, true); b.setSelected(on);
            b.setGravity(Gravity.CENTER);
            b.setPadding(mp(art != null ? 16 : 12), 0, mp(art != null ? 16 : 12), 0);
            if (on) b.setBackground(art != null ? plate(PLATE_ON, 0xFFFFF0C8, 999) : box(0xFF6B4F2B, 0, 0, 999));
            final boolean wantFull = i == 1;
            b.setOnClickListener(v -> { if (fullGuideMode != wantFull) toggleGuideMode(); refreshShell(true); });
            seg.addView(b, new LinearLayout.LayoutParams(WC, mp(30)));
        }
        if (guide.level == OotGuide.FULL) sh.addView(seg);
        if (sh.getChildCount() > 0) add(body, sh, MP, WC, 0, 14);

        if (areaFocusKind >= 0) {   // opened from a map pin: that kind's items first
            final int fk = areaFocusKind;
            java.util.Collections.sort(items, (a, b) -> Integer.compare(a.kind == fk ? 0 : 1, b.kind == fk ? 0 : 1));
        }
        boolean any = false, first = true;
        for (CompanionData.Item it : items) {
            if (isDone(it.id)) continue;
            any = true;
            boolean open = it.id.equals(expandedItemId) || (expandedItemId == null && first && guide.level == OotGuide.FULL);
            add(body, itemCard(ctx, it, open, first), MP, WC, 0, 8);
            first = false;
        }
        if (!any) {
            boolean more = guide.holdsBack(rid, this::isDone);
            TextView t = label(ctx, blind ? "Spoilers are off. What you find gets listed here, and your notes stay below." : more ? "Nothing more here for now. Come back when you've been to more places."
                    : items.isEmpty() ? "No collectibles are listed for this area." : "Everything here is found.", 14, 0xFFEBDCBB, false);
            t.setPadding(mp(14), mp(14), mp(14), mp(14));
            t.setBackground(card(false));
            add(body, t, MP, WC, 0, 8);
        }
        if (any && guide.holdsBack(rid, this::isDone)) {
            TextView t = label(ctx, "There's more here later on.", 13, MUTED_HI, false);
            t.setPadding(mp(4), 0, mp(4), 0);
            add(body, t, MP, WC, 0, 10);
        }
        if (found > 0) {   // found ones stay readable: tap for the hint, or mark one not found
            add(body, sectionTitle(ctx, "Found here"), MP, WC, 0, 16);
            for (CompanionData.Item it : items) if (isDone(it.id)) add(body, itemCard(ctx, it, it.id.equals(expandedItemId), false), MP, WC, 0, 8);
        }

        add(body, sectionTitle(ctx, "Your notes"), MP, WC, 0, 16);
        FlowLayout chips = new FlowLayout(ctx, mp(8));
        for (String[] tag : CompanionData.NOTE_TAGS) {
            final String tk = tag[0];
            String name = tag[1].indexOf(' ') > 0 ? tag[1].substring(tag[1].indexOf(' ') + 1) : tag[1];
            boolean on = isNoteTagOn(rid, tk);
            if (!on && (tk.equals("hook") && !guide.met("Hookshot") || tk.equals("storms") && !guide.met("Song of Storms") || tk.equals("bean") && !guide.beans())) continue;   // (names of things to come)
            LinearLayout c = row(ctx, 6);
            c.setPadding(mp(13), 0, mp(13), 0);
            c.setBackground(on ? plate(0xFF1E3A24, 0x8C3FD48E, 999) : art != null ? plate(PLATE, 0xFF7A5C34, 999) : dashed(0xFF7A5C34));
            if (on) c.addView(icon(ctx, IconView.CHECK, 0xFF8DEBBE), new LinearLayout.LayoutParams(mp(13), mp(13)));
            TextView tl = label(ctx, name, 13, on ? 0xFF8DEBBE : 0xFFE6D2AA, true);
            add(c, tl, WC, WC, 0, 6);
            c.setOnClickListener(v -> { toggleNoteTag(rid, tk); refreshShell(true); });
            chips.addView(c, new android.view.ViewGroup.LayoutParams(WC, mp(36)));
        }
        add(body, chips, MP, WC, 0, 8);
        if (guide.level != OotGuide.FULL) add(body, levelLink(ctx), MP, mp(48), 0, 14);
    }

    /** From an area or the checklist to the choice in the Journal. */
    private View levelLink(Context ctx) {
        TextView t = label(ctx, guide.level == OotGuide.BLIND ? "Want some help? Change it in the Journal" : "Want more, or less? Change it in the Journal", 13, 0xFFE6D2AA, true);
        t.setGravity(Gravity.CENTER);
        t.setBackground(plate(art != null ? PLATE : 0, art != null ? PLATE_LINE : 0xFF6B4F2B, 14));
        t.setOnClickListener(v -> showPage(PAGE_JOURNAL));
        return t;
    }

    private GradientDrawable dashed(int color) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(0);
        g.setCornerRadius(mp(999));
        g.setStroke(Math.max(1, mp(1)), color, mp(4), mp(3));
        return g;
    }

    private View itemCard(Context ctx, CompanionData.Item it, boolean open, boolean nearest) {
        LinearLayout card = row(ctx, 12);
        card.setGravity(Gravity.TOP);
        card.setPadding(mp(14), mp(12), mp(14), mp(12));
        card.setBackground(card(nearest || open && art != null));
        if (isDone(it.id)) card.setAlpha(0.72f);
        FrameLayout tile = new FrameLayout(ctx);
        int kc = kindColor(it.kind);
        String own = isDone(it.id) ? kindPic(it.kind).replace("Sign_00", "SignCheck_00").replace("Piece_00", "PieceCheck_00").replace("Treasure_00", "Treasure_01") : kindPic(it.kind);
        if (arted(own)) tile.addView(new PicView(ctx, art.get(own), 0), new LayoutParams(mp(40), mp(40), Gravity.CENTER));
        else {
            tile.setBackground(box(it.kind == CompanionData.KIND_SKULLTULA ? 0xFF2A220D : it.kind == CompanionData.KIND_HEART ? 0xFF2A1419 : it.kind == CompanionData.KIND_BEAN ? 0xFF17261A : 0xFF231736, 0, 0, 12));
            tile.addView(icon(ctx, kindGlyph(it.kind), it.kind == CompanionData.KIND_SKULLTULA ? GOLD_HI : kc), new LayoutParams(mp(22), mp(22), Gravity.CENTER));
        }
        card.addView(tile, new LinearLayout.LayoutParams(mp(44), mp(44)));
        LinearLayout c = col(ctx);
        boolean told = isDone(it.id) || guide.noteOpen(it.id);   // a closed one gives its kind, then a hint, then the rest
        TextView title = label(ctx, told ? it.title.replaceFirst("^#\\d+\\s*", "") : OotGuide.kindName(it.kind), 16, TEXT_MAIN, true);
        c.addView(title);
        if (!told && !open) { TextView tap = label(ctx, "Tap for a hint", 13, MUTED_HI, false); add(c, tap, WC, WC, 0, 4); }
        LinearLayout badges = row(ctx, 6);
        if (it.nightOnly) add(badges, badge(ctx, "Night", 0xFFB9CBFF, 0xFF1A2136), WC, WC, 0, 6);
        if (it.era == CompanionData.ERA_CHILD && guide.adult()) add(badges, badge(ctx, "Child", 0xFF8DEBBE, 0xFF10241B), WC, WC, 0, 6);
        if (it.era == CompanionData.ERA_ADULT) add(badges, badge(ctx, "Adult", 0xFFC9B78A, 0xFF2A220D), WC, WC, 0, 6);
        String req = told ? CompanionData.extractRequires(it) : "";
        if (!req.isEmpty()) add(badges, badge(ctx, "Needs " + req, 0xFFF5BE6A, 0xFF2A1C08), WC, WC, 0, 6);
        if (badges.getChildCount() > 0) add(c, badges, WC, WC, 0, 6);
        if (open) {
            TextView hint = label(ctx, guide.level == OotGuide.FULL ? guidanceText(it) : guide.told(told ? CompanionData.hintWithoutRequires(it) : CompanionData.shortHint(it)), 14, 0xFFEBDCBB, false);
            hint.setLineSpacing(0, 1.25f);
            add(c, hint, MP, WC, 0, 8);
            boolean wasDone = isDone(it.id);
            TextView found = label(ctx, wasDone ? "Mark as not found" : "Mark as found", 14, wasDone ? 0xFFE6D2AA : 0xFF8DEBBE, true);
            found.setGravity(Gravity.CENTER);
            found.setPadding(mp(16), 0, mp(16), 0);
            found.setBackground(wasDone ? plate(art != null ? PLATE : 0, 0xFF7A5C34, 12) : plate(0xFF1E3A24, 0x8C3FD48E, 12));
            found.setOnClickListener(v -> { toggleDone(it.id); expandedItemId = null; refreshShell(true); });
            LinearLayout fr = row(ctx, 8);
            fr.addView(found, new LinearLayout.LayoutParams(WC, mp(44)));
            if (!told) {
                TextView all = label(ctx, "Tell me how", 14, GOLD_HI, true);
                all.setGravity(Gravity.CENTER);
                all.setPadding(mp(16), 0, mp(16), 0);
                all.setBackground(plate(0xFF452F18, 0x80E7B95C, 12));
                all.setOnClickListener(v -> { guide.openNote(it.id); keepGuide(); expandedItemId = it.id; refreshShell(true); });
                add(fr, all, WC, mp(44), 0, 8);
            }
            add(c, fr, WC, WC, 0, 10);
        }
        add(card, c, 0, WC, 1f, 12);
        card.setOnClickListener(v -> { expandedItemId = open ? "" : it.id; refreshShell(true); });
        return card;
    }

    // ---- Checklist ----
    private CompanionData.Item[] kindItems(int kind) {
        return kind == CompanionData.KIND_SKULLTULA ? CompanionData.SKULLTULAS : kind == CompanionData.KIND_HEART ? CompanionData.HEART_PIECES : kind == CompanionData.KIND_BEAN ? CompanionData.BEANS : CompanionData.UPGRADES;
    }

    /** How many of a kind the guide shows right now. */
    private int shownCount(int kind) { int n = 0; for (CompanionData.Item it : kindItems(kind)) if (guide.shows(it, isDone(it.id))) n++; return n; }

    private int doneCount(CompanionData.Item[] arr) { int n = 0; for (CompanionData.Item it : arr) if (isDone(it.id)) n++; return n; }

    private int skCollected() { int d = doneCount(CompanionData.SKULLTULAS); return (liveOk && liveSk >= 0 && liveSk <= 100) ? Math.max(liveSk, 0) : d; }

    private boolean checklistMatch(CompanionData.Item it) {
        boolean done = isDone(it.id);
        if (activeFilter == FILTER_REMAINING && done) return false;
        if (activeFilter == FILTER_CHILD && (it.era & CompanionData.ERA_CHILD) == 0) return false;
        if (activeFilter == FILTER_ADULT && (it.era & CompanionData.ERA_ADULT) == 0) return false;
        if (activeFilter == FILTER_NIGHT && !it.nightOnly) return false;
        return true;
    }

    private void rebuildChecklistPage() {
        Context ctx = getContext();
        int skD = skCollected(), hpD = doneCount(CompanionData.HEART_PIECES), upD = doneCount(CompanionData.UPGRADES), bnD = doneCount(CompanionData.BEANS);
        boolean blind = guide.level == OotGuide.BLIND, full = guide.level == OotGuide.FULL;
        int total = 0; for (int k = 0; k < 4; k++) total += Math.max(shownCount(k), k == 0 ? skD : 0);
        LinearLayout body = pageFrame(checkPage, "Collectibles", "Checklist", blind ? String.valueOf(skD + hpD + upD + bnD) : (skD + hpD + upD + bnD) + " / " + total, full || blind ? "collected" : "found so far", null, 0);

        LinearLayout tiles = row(ctx, 8);
        tiles.setGravity(Gravity.TOP);
        String[] names = {"Skulltulas", "Hearts", "Upgrades", "Beans"};
        int[] dn = {skD, hpD, upD, bnD};
        if (!full && Math.max(shownCount(checkKind), dn[checkKind]) == 0) for (int k = 3; k >= 0; k--) if (Math.max(shownCount(k), dn[k]) > 0) checkKind = k;
        int[] tc = {GOLD_HI, 0xFFF48A9C, 0xFFCFA3FD, 0xFFA9E68A};
        int[] track = {0xFF3A3016, 0xFF3A1A22, 0xFF2C1C40, 0xFF1F3318};
        for (int k = 0; k < 4; k++) {
            final int kk = k;
            boolean on = checkKind == k;
            int n = Math.max(shownCount(k), dn[k]);
            if (!full && n == 0) continue;   // (a kind the player hasn't come across)
            LinearLayout t = col(ctx);
            t.setPadding(mp(12), mp(10), mp(12), mp(10));
            t.setBackground(art != null ? card(on) : on ? box(GOLD_CARD, ACCENT_GOLD, 2, 16) : box(CARD, 0, 0, 16)); t.setSelected(on);
            LinearLayout hr = row(ctx, 6); int is = arted(kindPic(k)) ? 24 : 15;
            hr.addView(pic(ctx, kindPic(k), kindGlyph(k), tc[k]), new LinearLayout.LayoutParams(mp(is), mp(is)));
            add(hr, label(ctx, names[k], 13, tc[k], true), WC, WC, 0, 6);
            t.addView(hr);
            add(t, label(ctx, blind ? String.valueOf(dn[k]) : dn[k] + " / " + n, 22, TEXT_MAIN, true), WC, WC, 0, 7);
            ProgressBarView pb = new ProgressBarView(ctx, n > 0 ? dn[k] / (float) n : 0f, kindColor(k), track[k]);
            add(t, pb, MP, mp(5), 0, 8);
            t.setOnClickListener(v -> { checkKind = kk; refreshShell(true); });
            add(tiles, t, 0, WC, 1f, 8);
        }
        if (tiles.getChildCount() > 0) add(body, tiles, MP, WC, 0, 0);

        if (checkKind == CompanionData.KIND_SKULLTULA && (full || !blind && guide.reached("kakariko") && skD > 0)) {   // (the house that pays for them stands in Kakariko)
            CompanionData.Milestone next = null;
            for (CompanionData.Milestone m : CompanionData.SKULLTULA_MILESTONES) if (m.count > skD) { next = m; break; }
            LinearLayout rs = row(ctx, 10);
            rs.setPadding(mp(14), mp(10), mp(14), mp(10));
            rs.setBackground(art != null ? card(false) : box(GOLD_CARD, 0, 0, 14)); int gs = arted("MapIconSign_00") ? 30 : 18;
            rs.addView(pic(ctx, "MapIconSign_00", IconView.GIFT, ACCENT_GOLD), new LinearLayout.LayoutParams(mp(gs), mp(gs)));
            add(rs, label(ctx, next != null ? (next.count - skD) + " more for the " + (full ? next.reward : "next reward") : "Every reward collected", 14, 0xFFD9CFB2, false), 0, WC, 1f, 10);
            if (next != null) add(rs, label(ctx, "reward at " + next.count, 12, MUTED_HI, false), WC, WC, 0, 10);
            add(body, rs, MP, WC, 0, 10);
        }

        LinearLayout chips = row(ctx, 6);
        String[] fl = {"Still to find", "All", "Child", "Adult", "Night"};
        int[] fv = {FILTER_REMAINING, FILTER_ALL, FILTER_CHILD, FILTER_ADULT, FILTER_NIGHT};
        if (!guide.adult()) { fl = new String[]{"Still to find", "All", "Night"}; fv = new int[]{FILTER_REMAINING, FILTER_ALL, FILTER_NIGHT}; if (activeFilter == FILTER_CHILD || activeFilter == FILTER_ADULT) activeFilter = FILTER_REMAINING; }
        for (int i = 0; i < fl.length; i++) {
            final int f = fv[i];
            boolean on = activeFilter == f;
            TextView c = label(ctx, fl[i], 14, on ? INK : 0xFFE6D2AA, true); c.setSelected(on);
            c.setGravity(Gravity.CENTER);
            c.setPadding(mp(art != null ? 20 : 14), 0, mp(art != null ? 20 : 14), 0);
            c.setBackground(art != null ? plate(on ? PLATE_ON : PLATE, on ? 0xFFFFF0C8 : PLATE_LINE, 999) : on ? box(TEXT_MAIN, 0, 0, 999) : box(0, 0xFF6B4F2B, 1, 999));
            c.setOnClickListener(v -> { activeFilter = f; refreshShell(true); });
            add(chips, c, WC, mp(36), 0, 6);
        }
        HorizontalScrollView hs = new HorizontalScrollView(ctx);
        hs.setHorizontalScrollBarEnabled(false);
        hs.addView(chips);
        if (!blind && total > 0) add(body, hs, MP, WC, 0, 10);

        java.util.ArrayList<CompanionData.Region> order = new java.util.ArrayList<>();
        CompanionData.Region live = CompanionData.regionById(liveRegionId);
        if (live != null) order.add(live);
        for (CompanionData.Region rg : CompanionData.REGIONS) if (rg != live) order.add(rg);
        CompanionData.Item[] arr = kindItems(checkKind);
        boolean anyShown = false;
        for (CompanionData.Region rg : order) {
            java.util.ArrayList<CompanionData.Item> list = new java.util.ArrayList<>();
            int left = 0;
            for (CompanionData.Item it : arr) if (rg.id.equals(it.regionId) && guide.shows(it, isDone(it.id))) { if (!isDone(it.id)) left++; if (blind || checklistMatch(it)) list.add(it); }
            if (list.isEmpty()) continue;
            anyShown = true;
            boolean open = openRegions.contains(rg.id);
            LinearLayout grp = col(ctx);
            grp.setBackground(card(open));
            LinearLayout h = row(ctx, 10);
            h.setPadding(mp(14), 0, mp(14), 0);
            if (open && art == null) h.setBackground(box(0xFF35251A, 0, 0, 16));
            if (rg == live) h.addView(pic(ctx, "MapIconPlayer_01", IconView.PIN, ACCENT_GOLD), new LinearLayout.LayoutParams(mp(art != null ? 20 : 16), mp(art != null ? 20 : 16)));
            add(h, label(ctx, guide.name(rg), 16, TEXT_MAIN, true), WC, WC, 0, 10);
            if (rg == live) add(h, label(ctx, "you are here", 12, GOLD_DIM, true), WC, WC, 0, 10);
            add(h, new View(ctx), 0, 1, 1f, 0);
            add(h, label(ctx, blind ? list.size() + " found" : left > 0 ? left + " left" : guide.holdsBack(rg.id, this::isDone) ? "for now" : "all found", 14, MUTED_HI, false), WC, WC, 0, 10);
            add(h, icon(ctx, open ? IconView.CHEVRON_UP : IconView.CHEVRON_DOWN, MUTED_HI), mp(16), mp(16), 0, 10);
            h.setOnClickListener(v -> { if (!openRegions.remove(rg.id)) openRegions.add(rg.id); refreshShell(true); });
            grp.addView(h, new LinearLayout.LayoutParams(MP, mp(50)));
            if (open) for (CompanionData.Item it : list) {
                View line = new View(ctx);
                line.setBackgroundColor(art != null ? 0x55A07A46 : CARD_LINE);
                LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(MP, Math.max(1, mp(0.5f))); if (art != null) { llp.leftMargin = mp(14); llp.rightMargin = mp(14); }
                grp.addView(line, llp);
                LinearLayout ir = row(ctx, 12);
                ir.setPadding(mp(14), mp(10), mp(14), mp(10));
                boolean d = isDone(it.id);
                FrameLayout cb = new FrameLayout(ctx);
                cb.setBackground(d ? box(ACCENT_GOLD, 0, 0, 6) : box(0, 0xFF8A6C42, 2, 6));
                if (d) cb.addView(icon(ctx, IconView.CHECK, 0xFF16120A), new LayoutParams(mp(14), mp(14), Gravity.CENTER));
                ir.addView(cb, new LinearLayout.LayoutParams(mp(22), mp(22)));
                boolean told = d || guide.noteOpen(it.id);
                TextView tt = label(ctx, told ? it.title.replaceFirst("^#\\d+\\s*", "") : OotGuide.kindName(it.kind), 15, d ? MUTED_HI : TEXT_MAIN, false);
                add(ir, tt, 0, WC, 1f, 12);
                if (it.nightOnly) add(ir, badge(ctx, "Night", 0xFFB9CBFF, 0xFF1A2136), WC, WC, 0, 8);
                else if (it.era == CompanionData.ERA_CHILD && guide.adult()) add(ir, badge(ctx, "Child", 0xFF8DEBBE, 0xFF10241B), WC, WC, 0, 8);
                else if (it.era == CompanionData.ERA_ADULT) add(ir, badge(ctx, "Adult", 0xFFC9B78A, 0xFF2A220D), WC, WC, 0, 8);
                ir.setMinimumHeight(mp(46));
                if (!told) {   // the row doesn't say which one it is: it leads to the hint, and the box still ticks it
                    add(ir, label(ctx, "Hint", 13, GOLD_DIM, true), WC, WC, 0, 8);
                    cb.setOnClickListener(v -> { toggleDone(it.id); refreshShell(true); });
                    ir.setOnClickListener(v -> { areaPageRid = it.regionId; areaFocusKind = it.kind; expandedItemId = it.id; showPage(PAGE_AREA); });
                } else ir.setOnClickListener(v -> { toggleDone(it.id); refreshShell(true); });
                grp.addView(ir, new LinearLayout.LayoutParams(MP, WC));
            }
            add(body, grp, MP, WC, 0, 10);
        }
        if (!anyShown) add(body, label(ctx, blind ? "Nothing marked as found yet." : full ? "Nothing matches this filter." : "Nothing here yet. This fills in as you reach new places.", 14, MUTED_HI, false), MP, WC, 0, 16);
        else if (!full && !blind) add(body, label(ctx, "More places show up here once you've been to them.", 13, MUTED_HI, false), MP, WC, 0, 12);
        if (!full) add(body, levelLink(ctx), MP, mp(48), 0, 14);
    }

    // ---- Songs ----
    private java.util.List<String> songKeys(CompanionData.Song s) { return OotGuide.keys(s); }

    private View keyCap(Context ctx, String k, boolean big) {
        if (arted("OcarinaButton" + k + "_00")) return new PicView(ctx, art.get("OcarinaButton" + k + "_00"), 0xFFFFF4DA);
        TextView t = label(ctx, k, big ? 18 : 12, big ? GOLD_HI : 0xFFF9EED6, true);
        t.setGravity(Gravity.CENTER);
        t.setBackground(big ? box(0xFF1A110B, ACCENT_GOLD, 2, 12) : box(0xFF1A110B, 0xFF7A5C34, 1, 8));
        return t;
    }

    private String played = "";              // notes put in on the songbook page, as key letters
    private boolean playedWrong;

    private void rebuildSongsPage() {
        Context ctx = getContext();
        java.util.ArrayList<CompanionData.Song> known = new java.util.ArrayList<>();
        for (CompanionData.Song s : CompanionData.SONGS) if (guide.knows(s)) known.add(s);
        LinearLayout body = pageFrame(songsPage, "Ocarina", "Songbook", String.valueOf(known.size()), known.size() == 1 ? "song" : "songs", null, 1);
        boolean own = art != null && art.title != null && arted("OcarinaBgLarge_01", "OcarinaMelodyBase_00", "OcarinaMelodyBgOutline_00", "OcarinaMelodyGlow_00", "OcarinaButtonA_00", "OcarinaButtonL_00", "OcarinaButtonR_00", "OcarinaButtonX_00", "OcarinaButtonY_00", "OcarinaMelodyIcon_00", "OcarinaMelodyIcon_12");
        if (own && !known.isEmpty()) songScore(ctx, body, known);
        else if (known.isEmpty()) {
            TextView t = label(ctx, "Songs show up here once you've learned them.", 14, 0xFFEBDCBB, false);
            t.setPadding(mp(14), mp(14), mp(14), mp(14));
            t.setBackground(card(false));
            add(body, t, MP, WC, 0, 0);
        } else {
            String fname = prefs.getString("featured_song", "");
            CompanionData.Song feat = known.get(0);
            for (CompanionData.Song s : known) if (s.name.equals(fname)) feat = s;

            LinearLayout fc = col(ctx);
            fc.setPadding(mp(14), mp(12), mp(14), mp(14));
            fc.setBackground(box(GOLD_CARD, 0x8CE5BD57, 1, 18));
            LinearLayout fr = row(ctx, 10);
            add(fr, serif(ctx, feat.name, 28), 0, WC, 1f, 0);
            if (feat.warp) add(fr, badge(ctx, "Warp", 0xFF8FDDEB, 0xFF101C22), WC, WC, 0, 10);
            fc.addView(fr);
            FlowLayout keys = new FlowLayout(ctx, mp(8));
            for (String k : songKeys(feat)) keys.addView(keyCap(ctx, k, true), new android.view.ViewGroup.LayoutParams(mp(44), mp(40)));
            add(fc, keys, MP, WC, 0, 12);
            String use = guide.use(feat, this::isDone);
            if (use != null) add(fc, label(ctx, use, 14, 0xFFEBDCBB, false), WC, WC, 0, 12);
            if (guide.putIn(feat)) {
                final CompanionData.Song out = feat;
                TextView b = label(ctx, "Don't know it yet? Take it out", 13, 0xFFE6D2AA, true);
                b.setGravity(Gravity.CENTER_VERTICAL);
                b.setOnClickListener(v -> { if (guide.takeOut(out)) keepGuide(); refreshShell(true); });
                add(fc, b, WC, mp(40), 0, 6);
            }
            add(body, fc, MP, WC, 0, 0);

            int nw = 0; for (CompanionData.Song s : known) if (s.warp) nw++;
            if (nw < known.size()) add(body, sectionTitle(ctx, "Melodies"), MP, WC, 0, 14);
            for (CompanionData.Song s : known) if (!s.warp) add(body, songRow(ctx, s, s == feat), MP, mp(52), 0, 6);

            if (nw > 0) {
                LinearLayout wh = row(ctx, 12);
                wh.setPadding(mp(12), 0, mp(12), 0);
                wh.setBackground(box(0xFF101C22, 0xFF1E4250, 1, 14));
                wh.addView(icon(ctx, IconView.WARP, ACCENT_CYAN), new LinearLayout.LayoutParams(mp(20), mp(20)));
                add(wh, label(ctx, nw + (nw == 1 ? " warp song" : " warp songs"), 15, TEXT_MAIN, true), 0, WC, 1f, 12);
                add(wh, label(ctx, warpsOpen ? "Hide" : "Show", 13, 0xFF8FDDEB, false), WC, WC, 0, 10);
                add(wh, icon(ctx, warpsOpen ? IconView.CHEVRON_UP : IconView.CHEVRON_DOWN, 0xFF8FDDEB), mp(16), mp(16), 0, 8);
                wh.setOnClickListener(v -> { warpsOpen = !warpsOpen; refreshShell(true); });
                add(body, sectionTitle(ctx, "Warp songs"), MP, WC, 0, 14);
                add(body, wh, MP, mp(52), 0, 8);
                if (warpsOpen) for (CompanionData.Song s : known) if (s.warp) add(body, songRow(ctx, s, s == feat), MP, mp(52), 0, 6);
            }
        }
        if (guide.level != OotGuide.FULL) add(body, noteEntry(ctx), MP, WC, 0, 16);
    }

    /** The songbook as the game shows one: the song on its parchment with every note at its height, and below it the signs of the songs the player knows */
    private void songScore(Context ctx, LinearLayout body, java.util.ArrayList<CompanionData.Song> known) {
        String fname = prefs.getString("featured_song", ""); CompanionData.Song feat = known.get(0); for (CompanionData.Song s : known) if (s.name.equals(fname)) feat = s; final int ink = 0xFF4A2A12;
        LinearLayout fc = col(ctx); fc.setPadding(mp(28), mp(18), mp(28), mp(20)); fc.setBackground(new OotArt.Frame(new android.graphics.Rect(14, 31, 1239, 504), new android.graphics.Rect(120, 100, 120, 100), uiScale * 0.42f, art.get("OcarinaBgLarge_01"), -1));
        LinearLayout fr = row(ctx, 12); int no = OotArt.song(feat.name); if (no >= 0 && arted(songPic(no))) fr.addView(new PicView(ctx, art.get(songPic(no)), darker(OotArt.songColor(no))), new LinearLayout.LayoutParams(mp(38), mp(38)));
        LinearLayout tc = col(ctx); TextView t = serif(ctx, feat.name, 29); t.setTextColor(ink); tc.addView(t); add(fr, tc, 0, WC, 1f, 12); if (feat.warp) { TextView w = label(ctx, "Warp", 14, 0xFF7A4A1E, true); add(fr, w, WC, WC, 0, 8); } fc.addView(fr);
        add(fc, new ScoreView(ctx, songKeys(feat)), MP, mp(128), 0, 6);
        String use = guide.use(feat, this::isDone); if (use != null) { TextView u = label(ctx, use, 16, ink, false); u.setGravity(Gravity.CENTER); add(fc, u, MP, WC, 0, 8); }
        if (guide.putIn(feat)) { final CompanionData.Song out = feat; TextView b = label(ctx, "Don't know it yet? Take it out", 14, 0xFF7A4A1E, true); b.setGravity(Gravity.CENTER); b.setOnClickListener(v -> { if (guide.takeOut(out)) keepGuide(); refreshShell(true); }); add(fc, b, MP, mp(40), 0, 4); }
        add(body, fc, MP, WC, 0, 0);
        int nw = 0; for (CompanionData.Song s : known) if (s.warp) nw++;
        if (nw < known.size()) { add(body, sectionTitle(ctx, "Melodies"), MP, WC, 0, 14); signs(ctx, body, known, false, feat); }
        if (nw > 0) { add(body, sectionTitle(ctx, nw + (nw == 1 ? " warp song" : " warp songs")), MP, WC, 0, 14); signs(ctx, body, known, true, feat); }
    }
    private static String songPic(int no) { return "OcarinaMelodyIcon_" + (no < 10 ? "0" : "") + no; }
    private static int darker(int c) { return 0xFF000000 | (int) ((c >> 16 & 255) * 0.62f) << 16 | (int) ((c >> 8 & 255) * 0.55f) << 8 | (int) ((c & 255) * 0.5f); }

    private void signs(Context ctx, LinearLayout body, java.util.ArrayList<CompanionData.Song> known, boolean warp, CompanionData.Song feat) {
        LinearLayout r = null; int k = 0;
        for (CompanionData.Song s : known) {
            if (s.warp != warp) continue; if (k++ % 6 == 0) { r = row(ctx, 4); r.setGravity(Gravity.TOP); add(body, r, MP, WC, 0, 10); }
            boolean on = s == feat; int no = OotArt.song(s.name), color = no >= 0 ? OotArt.songColor(no) : GOLD_HI; LinearLayout c = col(ctx); c.setGravity(Gravity.CENTER_HORIZONTAL); FrameLayout m = new FrameLayout(ctx); android.graphics.Rect all = new android.graphics.Rect(0, 0, 160, 160), cut = new android.graphics.Rect(80, 80, 80, 80);
            m.setBackground(on ? new OotArt.Frame(all, cut, 0, art.get("OcarinaMelodyGlow_00"), 0xFFFFD27A, art.get("OcarinaMelodyBase_00"), 0xFF533A1C, art.get("OcarinaMelodyBgOutline_00"), 0xFFFFE6A8) : new OotArt.Frame(all, cut, 0, art.get("OcarinaMelodyBase_00"), 0xE6301F12, art.get("OcarinaMelodyBgOutline_00"), 0xFFA07A46));
            if (no >= 0 && arted(songPic(no))) m.addView(new PicView(ctx, art.get(songPic(no)), color), new LayoutParams(mp(36), mp(36), Gravity.CENTER)); c.addView(m, new LinearLayout.LayoutParams(mp(68), mp(68)));
            TextView n = label(ctx, s.name, 13, on ? 0xFFFFF3D6 : 0xFFE6D2AA, true); n.setGravity(Gravity.CENTER); add(c, n, MP, WC, 0, 2); c.setContentDescription(s.name); c.setSelected(on);
            c.setOnClickListener(v -> { prefs.edit().putString("featured_song", s.name).apply(); refreshShell(true); }); add(r, c, 0, WC, 1f, 4);
        }
        for (; r != null && k % 6 != 0; k++) add(r, new View(ctx), 0, 1, 1f, 4);   // (a short row keeps the columns)
    }

    /** A song's notes on five lines, each button at its note's height (the ocarina's five notes, low to high: L, R, A, Y, X) */
    final class ScoreView extends View {
        private final java.util.List<String> keys; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        ScoreView(Context c, java.util.List<String> keys) { super(c); this.keys = keys; setContentDescription("Notes " + TextUtils.join(", ", keys)); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), top = h * 0.2f, gap = h * 0.162f, r = Math.min(gap * 1.08f, w / (keys.size() + 1) * 0.44f); p.setColorFilter(null); p.setColor(0x80704A22); p.setStrokeWidth(Math.max(1, mp(1.2f)));
            for (int i = 0; i < 5; i++) c.drawLine(0, top + gap * i, w, top + gap * i, p);
            float step = Math.min(w / (keys.size() + 0.6f), mp(74)), x = w / 2 - step * (keys.size() - 1) / 2f;
            for (String k : keys) { int at = "XYARL".indexOf(k); Bitmap b = art.get("OcarinaButton" + k + "_00"); float y = top + gap * at; p.setColor(0xFFFFFFFF); if (b != null) { p.setColorFilter(OotArt.tint(0xFF6A4420)); OotArt.put(c, b, x, y + mp(1.4f), r * 1.04f, 0, p); p.setColorFilter(OotArt.tint(0xFFFFF4DA)); OotArt.put(c, b, x, y, r, 0, p); } p.setColorFilter(null); x += step; }
        }
    }

    /** A song the guide can't tell was learned: its notes, all of them, put it in the book. It says nothing about songs the player doesn't know. */
    private View noteEntry(Context ctx) {
        LinearLayout c = col(ctx);
        c.setPadding(mp(14), mp(12), mp(14), mp(14));
        c.setBackground(card(false));
        c.addView(sectionTitle(ctx, "Learned a new one?"));
        TextView sub = label(ctx, playedWrong ? "That didn't match. Tap every note of the song, then Add." : "It adds itself later in the game. To add it now, tap all of its notes, then Add.", 13, playedWrong ? 0xFFF5BE6A : 0xFFEBDCBB, false);
        add(c, sub, MP, WC, 0, 6);
        LinearLayout ks = row(ctx, 8);
        for (String k : new String[]{"L", "R", "X", "Y", "A"}) {
            View b = keyCap(ctx, k, true);
            b.setContentDescription("Note " + k);
            b.setOnClickListener(v -> playNote(k));
            add(ks, b, 0, mp(48), 1f, 8);
        }
        add(c, ks, MP, WC, 0, 12);
        LinearLayout got = row(ctx, 6);
        for (int i = 0; i < OotGuide.MOST_NOTES; i++) {
            View d = i < played.length() ? keyCap(ctx, played.substring(i, i + 1), false) : new View(ctx);
            if (i >= played.length()) d.setBackground(dashed(0xFF7A5C34));
            add(got, d, mp(26), mp(26), 0, 6);
        }
        add(c, got, WC, WC, 0, 12);
        if (!played.isEmpty()) {
            LinearLayout act = row(ctx, 10);
            TextView clear = label(ctx, "Clear", 14, 0xFFE6D2AA, true), done = label(ctx, "Add", 14, 0xFF16120A, true);
            clear.setGravity(Gravity.CENTER); clear.setBackground(plate(art != null ? PLATE : 0xFF1A110B, 0xFF7A5C34, 12));
            done.setGravity(Gravity.CENTER); done.setBackground(plate(ACCENT_GOLD, art != null ? 0xFFFFF0C8 : 0, 12));
            clear.setOnClickListener(v -> { played = ""; refreshShell(true); });
            done.setOnClickListener(v -> addPlayed());
            add(act, clear, 0, mp(44), 1f, 0);
            add(act, done, 0, mp(44), 1f, 10);
            add(c, act, MP, WC, 0, 12);
        }
        return c;
    }

    private void playNote(String k) {
        playedWrong = false;
        if (played.length() < OotGuide.MOST_NOTES) played += k;
        refreshShell(true);
    }

    /** Nothing is said before the player asks for it: a song's name never comes up while notes are only being tried. */
    private void addPlayed() {
        CompanionData.Song s = OotGuide.byNotes(java.util.Arrays.asList(played.split("")));
        played = ""; playedWrong = s == null;
        if (s != null) { guide.learn(s); keepGuide(); if (s.warp) warpsOpen = true; prefs.edit().putString("featured_song", s.name).apply(); }
        refreshShell(true);
    }

    private View songRow(Context ctx, CompanionData.Song s, boolean featured) {
        LinearLayout r = row(ctx, 12);
        r.setPadding(mp(12), 0, mp(12), 0);
        r.setBackground(featured ? box(GOLD_CARD, 0x66E5BD57, 1, 14) : box(CARD, CARD_LINE, 1, 14));
        LinearLayout c = col(ctx);
        c.addView(label(ctx, s.name, 15, TEXT_MAIN, true));
        String sub = guide.use(s, this::isDone);
        if (sub != null && s.warp && s.targetRegionId != null) { CompanionData.Region tr = CompanionData.regionById(s.targetRegionId); if (tr != null) sub = "Warp to " + tr.name; }
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(WC, WC);
        lp.topMargin = mp(3);
        if (sub != null) c.addView(label(ctx, sub, 12, MUTED_HI, false), lp);
        add(r, c, 0, WC, 1f, 0);
        LinearLayout ks = row(ctx, 4);
        for (String k : songKeys(s)) add(ks, keyCap(ctx, k, false), mp(26), mp(26), 0, 4);
        add(r, ks, WC, WC, 0, 8);
        r.setOnClickListener(v -> { prefs.edit().putString("featured_song", s.name).apply(); refreshShell(true); });
        return r;
    }

    // ---- Journal ----
    private long startOverAsked;

    /** How much the guide shows, and hiding it all again for a new game. */
    private View levelCard(Context ctx) {
        LinearLayout c = col(ctx);
        c.setPadding(mp(14), mp(12), mp(14), mp(14));
        c.setBackground(card(false));
        c.addView(sectionTitle(ctx, "How much to show"));
        LinearLayout seg = row(ctx, 4);
        seg.setPadding(mp(4), mp(4), mp(4), mp(4));
        seg.setBackground(plate(0xFF20150D, 0xFF6B4F2B, 999));
        String[] n = {"No spoilers", "As I play", "Everything"};
        for (int i = 0; i < 3; i++) {
            final int lv = i;
            boolean on = guide.level == i;
            TextView b = label(ctx, n[i], 13, on ? 0xFF16120A : 0xFFE6D2AA, true);
            b.setGravity(Gravity.CENTER);
            if (on) b.setBackground(plate(ACCENT_GOLD, art != null ? 0xFFFFF0C8 : 0, 999));
            b.setSelected(on);
            b.setOnClickListener(v -> setGuideLevel(lv));
            add(seg, b, 0, mp(40), 1f, 4);
        }
        add(c, seg, MP, WC, 0, 10);
        String[] says = {"Only the map you're on, what you've found, songs you know and your own notes.",
                "Places, songs and things to find open once you've been there. Tap one for a hint, tap again for the rest.",
                "The whole guide, from the first minute."};
        TextView t = label(ctx, says[guide.level], 13, 0xFFEBDCBB, false);
        t.setLineSpacing(0, 1.2f);
        add(c, t, MP, WC, 0, 10);
        if (guide.level != OotGuide.FULL && guide.reachedCount() > 1) {
            boolean ask = startOverAsked != 0;
            TextView b = label(ctx, ask ? "Tap again to hide everything" : "New game? Hide it all again", 13, ask ? 0xFFF5BE6A : 0xFFE6D2AA, true);
            b.setGravity(Gravity.CENTER);
            b.setBackground(plate(art != null ? PLATE : 0, ask ? 0x80F5BE6A : 0xFF6B4F2B, 12));
            b.setOnClickListener(v -> {
                if (startOverAsked == 0) startOverAsked = System.currentTimeMillis();
                else { startOverAsked = 0; guide.startOver(); keepFog(); android.content.SharedPreferences.Editor e = prefs.edit(); fogs.clear(); for (String k : prefs.getAll().keySet()) if (k.startsWith(titleKey + "fog_")) e.remove(k); e.apply(); keepGuide(); if (!guide.adult()) setAdultTimeline(false); }
                refreshShell(true);
            });
            add(c, b, MP, mp(44), 0, 12);
        }
        return c;
    }

    /** What the player carries, as the game's quest page has it: the heart that fills with every four pieces, the hearts, the rupees, the magic */
    private View statusCard(Context ctx, int pieces, String magic, String bombs, boolean full) {
        LinearLayout r = row(ctx, 16); r.setPadding(mp(18), mp(12), mp(18), mp(12)); r.setBackground(card(true)); int q = pieces % 4; boolean hp = full || guide.shows(CompanionData.HEART_PIECES[0], false) || pieces > 0;
        if (hp) {
            LinearLayout g = col(ctx); g.setGravity(Gravity.CENTER_HORIZONTAL); FrameLayout gem = new FrameLayout(ctx); gem.addView(new PicView(ctx, art.get(q == 0 ? "CollectHeartPiece_03" : "CollectHeartPiece_0" + (q - 1)), 0), new LayoutParams(MP, MP)); g.addView(gem, new LinearLayout.LayoutParams(mp(92), mp(80)));
            add(g, label(ctx, q + " of 4 pieces", 14, 0xFFEBDCBB, true), WC, WC, 0, 4); r.addView(g);
        }
        LinearLayout c = col(ctx); HeartsView h = new HeartsView(ctx, 25); h.set(liveOk ? liveLife : 0, liveOk && liveMaxLife > 0 ? liveMaxLife : 12); c.addView(h);
        LinearLayout n = row(ctx, 18); figure(ctx, n, "Nt_RupeeIconNew_00", IconView.RUPEE, ACCENT_DONE, liveOk ? String.valueOf(liveRupees) : "\u2014"); if (full || guide.met("Bombs")) figure(ctx, n, "MapIconGoronShop_00", IconView.BOMB, 0xFF8FA8E8, bombs); add(c, n, WC, WC, 0, 10);
        if (liveOk && liveMaxMagic > 0) { MagicView m = new MagicView(ctx, liveMagic / (float) liveMaxMagic); m.setContentDescription("Magic " + magic); add(c, m, MP, mp(14), 0, 12); }
        add(r, c, 0, WC, 1f, 16); return r;
    }
    private void figure(Context ctx, LinearLayout to, String name, int glyph, int color, String value) { LinearLayout f = row(ctx, 7); f.addView(pic(ctx, name, glyph, color), new LinearLayout.LayoutParams(mp(26), mp(30))); add(f, label(ctx, value, 24, TEXT_MAIN, true), WC, WC, 0, 7); add(to, f, WC, WC, 0, 18); }
    /** The magic meter: the game's green bar in its frame */
    final class MagicView extends View {
        private final float full; private final Paint p = new Paint(Paint.FILTER_BITMAP_FLAG); MagicView(Context c, float full) { super(c); this.full = Math.max(0, Math.min(1, full)); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(); p.setColorFilter(null); p.setColor(0xFF140C06); c.drawRect(0, 0, w, h, p); Bitmap b = art == null ? null : art.get("MpGaugeCenter_00"); p.setColor(0xFF39B469);
            if (b != null) c.drawBitmap(b, new android.graphics.Rect(0, 0, Math.max(1, (int) (b.getWidth() * full)), b.getHeight()), new RectF(0, mp(2), w * full, h - mp(2)), p); else c.drawRect(0, mp(2), w * full, h - mp(2), p);
            Bitmap f = art == null ? null : art.get("MpGaugeBaseFrame_00"); if (f != null) { p.setColorFilter(OotArt.tint(0xFFE7B95C)); c.drawBitmap(f, null, new RectF(0, 0, w, h), p); }
        }
    }

    private void rebuildJournalPage() {
        Context ctx = getContext();
        int skD = skCollected(), hpD = doneCount(CompanionData.HEART_PIECES), upD = doneCount(CompanionData.UPGRADES) + doneCount(CompanionData.BEANS);   // (beans counted with the upgrades here)
        boolean full = guide.level == OotGuide.FULL;
        int total = CompanionData.SKULLTULAS.length + CompanionData.HEART_PIECES.length + CompanionData.UPGRADES.length + CompanionData.BEANS.length;
        float pct = total > 0 ? (skD + hpD + upD) / (float) total : 0f;
        RingView ring = full ? new RingView(ctx, pct) : null;
        if (full) ring.setLayoutParams(new LinearLayout.LayoutParams(mp(60), mp(60)));
        LinearLayout body = pageFrame(journalPage, "Alpine journal", "Journal", art == null ? null : full ? (skD + hpD + upD) + " / " + total : String.valueOf(skD + hpD + upD), full ? "found" : "found so far", ring, 0);

        LinearLayout tiles = row(ctx, 8);
        tiles.setGravity(Gravity.TOP);
        boolean live = liveOk;
        String hearts = live && liveMaxLife > 0 ? (liveLife / 4) + "/" + (liveMaxLife / 4) : "\u2014";
        String rupees = live ? String.valueOf(liveRupees) : "\u2014";
        String magic = live && liveMaxMagic > 0 ? liveMagic + "/" + liveMaxMagic : (live ? "None" : "\u2014");
        String bombs = live ? String.valueOf(liveBmb) : "\u2014";
        Object[][] t = {
            {IconView.HEART, ACCENT_HEART, 0xFF1F1216, 0xFF3E2229, 0xFFD9A3AE, hearts, "Hearts"},
            {IconView.RUPEE, ACCENT_DONE, 0xFF10241B, 0xFF1F4A36, 0xFF8DD9B5, rupees, "Rupees"},
            {IconView.BOLT, 0xFF7FA8FF, 0xFF121A2A, 0xFF243458, 0xFFA3B8E6, magic, "Magic"},
            {IconView.BOMB, ACCENT_GOLD, GOLD_CARD, GOLD_LINE, 0xFFC9B78A, bombs, "Bombs"}};
        boolean own = arted("CollectHeartPiece_03", "HeartW_00_ASTC4x4", "HeartFrame_00", "HeartBase_00", "Nt_RupeeIconNew_00");
        if (own) body.addView(statusCard(ctx, hpD, magic, bombs, full));
        for (Object[] o : t) {
            if (own) break;
            if (!full && ("Magic".equals(o[6]) && !(live && liveMaxMagic > 0) || "Bombs".equals(o[6]) && !guide.met("Bombs"))) continue;   // (not theirs yet)
            LinearLayout c = col(ctx);
            c.setPadding(mp(12), mp(10), mp(12), mp(10));
            c.setBackground(box((Integer) o[2], (Integer) o[3], 1, 14));
            c.addView(icon(ctx, (Integer) o[0], (Integer) o[1]), new LinearLayout.LayoutParams(mp(18), mp(18)));
            add(c, label(ctx, (String) o[5], 18, TEXT_MAIN, true), WC, WC, 0, 6);
            add(c, label(ctx, (String) o[6], 12, (Integer) o[4], false), WC, WC, 0, 4);
            add(tiles, c, 0, WC, 1f, 8);
        }
        if (!own) add(body, tiles, MP, WC, 0, 0);
        add(body, levelCard(ctx), MP, WC, 0, 12);

        if (full || guide.level == OotGuide.PLAY && guide.reached("kakariko") && skD > 0) {
        LinearLayout rw = col(ctx);
        rw.setPadding(mp(14), mp(12), mp(14), mp(12));
        rw.setBackground(card(false));
        LinearLayout rh = row(ctx, 8);
        add(rh, sectionTitle(ctx, "Skulltula rewards"), 0, WC, 1f, 0);
        add(rh, label(ctx, skD + " tokens", 13, GOLD_DIM, true), WC, WC, 0, 8);
        rw.addView(rh);
        add(rw, new RewardTrack(ctx, skD), MP, mp(96), 0, 10);
        add(body, rw, MP, WC, 0, 12);
        }

        java.util.ArrayList<String[]> notes = new java.util.ArrayList<>();
        for (CompanionData.Region rg : CompanionData.REGIONS) for (String[] tag : CompanionData.NOTE_TAGS)
            if (isNoteTagOn(rg.id, tag[0])) { notes.add(new String[]{rg.id, guide.name(rg), tag[1].indexOf(' ') > 0 ? tag[1].substring(tag[1].indexOf(' ') + 1) : tag[1], tag[0]}); break; }
        LinearLayout nh = row(ctx, 8);
        add(nh, sectionTitle(ctx, "Notes across areas"), 0, WC, 1f, 0);
        add(nh, label(ctx, notes.size() + (notes.size() == 1 ? " area" : " areas"), 13, MUTED_HI, false), WC, WC, 0, 8);
        add(body, nh, MP, WC, 0, 14);
        if (notes.isEmpty()) add(body, label(ctx, "Tags you set on an area's page show up here.", 14, MUTED_HI, false), WC, WC, 0, 8);
        for (String[] n : notes) {
            LinearLayout r = row(ctx, 12);
            r.setPadding(mp(14), 0, mp(14), 0);
            r.setBackground(card(false));
            add(r, label(ctx, n[1], 15, TEXT_MAIN, true), 0, WC, 1f, 0);
            boolean night = "night".equals(n[3]), need = n[3].startsWith("hook") || n[3].startsWith("storms");
            add(r, badge(ctx, n[2], night ? 0xFFB9CBFF : need ? 0xFFF5BE6A : 0xFF8DEBBE, night ? 0xFF1A2136 : need ? 0xFF2A1C08 : 0xFF10241B), WC, WC, 0, 8);
            add(r, icon(ctx, IconView.CHEVRON_RIGHT, 0xFFB8965C), mp(16), mp(16), 0, 8);
            final String rid = n[0];
            r.setOnClickListener(v -> { areaPageRid = rid; expandedItemId = null; showPage(PAGE_AREA); });
            add(body, r, MP, mp(50), 0, 6);
        }

        TextView dim = label(ctx, "Dim this screen", 14, 0xFFE6D2AA, true);
        dim.setGravity(Gravity.CENTER);
        dim.setBackground(plate(art != null ? PLATE : 0, art != null ? PLATE_LINE : 0xFF6B4F2B, 14));
        dim.setOnClickListener(v -> setDimmed(true));
        add(body, dim, MP, mp(48), 0, 16);
    }

    // ---- small custom views ----
    /** Stroke icons drawn in a 24-unit box (the mockup's icon set). */
    static final class IconView extends View {
        static final int MAP = 0, PIN = 1, LIST = 2, MUSIC = 3, BOOK = 4, BACK = 5, PLUS = 6, MINUS = 7, TARGET = 8, CHECK = 9,
                HEART = 10, STAR = 11, SKULL = 12, GIFT = 13, CHEVRON_RIGHT = 14, CHEVRON_DOWN = 15, CHEVRON_UP = 16, WARP = 17,
                RUPEE = 18, BOLT = 19, BOMB = 20, LEAF = 21;
        private int glyph, color;
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        IconView(Context c, int glyph, int color) { super(c); this.glyph = glyph; this.color = color; setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        void setColor(int c) { if (c != color) { color = c; invalidate(); } }
        void setGlyph(int g) { if (g != glyph) { glyph = g; invalidate(); } }
        @Override protected void onDraw(Canvas c) {
            float s = Math.min(getWidth(), getHeight()) / 24f;
            if (s <= 0) return;
            c.save();
            c.translate((getWidth() - 24 * s) / 2f, (getHeight() - 24 * s) / 2f);
            c.scale(s, s);
            p.setColor(color);
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeWidth(2.2f);
            p.setStrokeCap(Paint.Cap.ROUND);
            p.setStrokeJoin(Paint.Join.ROUND);
            path.reset();
            switch (glyph) {
                case MAP: path.moveTo(9, 4); path.lineTo(3, 6); path.lineTo(3, 20); path.lineTo(9, 18); path.lineTo(15, 20); path.lineTo(21, 18); path.lineTo(21, 4); path.lineTo(15, 6); path.close();
                    path.moveTo(9, 4); path.lineTo(9, 18); path.moveTo(15, 6); path.lineTo(15, 20); break;
                case PIN: path.moveTo(12, 21); path.cubicTo(12, 21, 5, 14.8f, 5, 9.5f); path.cubicTo(5, 5.6f, 8.1f, 2.5f, 12, 2.5f); path.cubicTo(15.9f, 2.5f, 19, 5.6f, 19, 9.5f); path.cubicTo(19, 14.8f, 12, 21, 12, 21); path.close();
                    path.addCircle(12, 9.5f, 2.5f, Path.Direction.CW); break;
                case LIST: for (int i = 0; i < 3; i++) { float y = 6 + i * 6; path.moveTo(9, y); path.lineTo(20, y); path.moveTo(3.5f, y); path.lineTo(5, y + 1.5f); path.lineTo(7.5f, y - 1); } break;
                case MUSIC: path.moveTo(9, 18); path.lineTo(9, 5); path.lineTo(20, 3); path.lineTo(20, 16); path.addCircle(6, 18, 3, Path.Direction.CW); path.addCircle(17, 16, 3, Path.Direction.CW); break;
                case BOOK: path.moveTo(5, 4); path.lineTo(16, 4); path.quadTo(19, 4, 19, 7); path.lineTo(19, 20); path.lineTo(8, 20); path.quadTo(5, 20, 5, 17); path.close();
                    path.moveTo(5, 17); path.quadTo(5, 14, 8, 14); path.lineTo(19, 14); path.moveTo(9, 8); path.lineTo(15, 8); break;
                case BACK: path.moveTo(15, 6); path.lineTo(9, 12); path.lineTo(15, 18); break;
                case PLUS: path.moveTo(12, 5); path.lineTo(12, 19); path.moveTo(5, 12); path.lineTo(19, 12); break;
                case MINUS: path.moveTo(5, 12); path.lineTo(19, 12); break;
                case TARGET: path.addCircle(12, 12, 3, Path.Direction.CW); path.addCircle(12, 12, 8, Path.Direction.CW);
                    path.moveTo(12, 2); path.lineTo(12, 5); path.moveTo(12, 19); path.lineTo(12, 22); path.moveTo(2, 12); path.lineTo(5, 12); path.moveTo(19, 12); path.lineTo(22, 12); break;
                case CHECK: p.setStrokeWidth(3f); path.moveTo(5, 12); path.lineTo(10, 17); path.lineTo(19, 7); break;
                case HEART: p.setStyle(Paint.Style.FILL); path.moveTo(12, 21); path.cubicTo(12, 21, 4.5f, 16.4f, 2.7f, 11.6f); path.cubicTo(1.4f, 8, 3.6f, 4.5f, 7.2f, 4.5f);
                    path.cubicTo(9.2f, 4.5f, 10.8f, 5.6f, 12, 7.3f); path.cubicTo(13.2f, 5.6f, 14.8f, 4.5f, 16.8f, 4.5f); path.cubicTo(20.4f, 4.5f, 22.6f, 8, 21.3f, 11.6f); path.cubicTo(19.5f, 16.4f, 12, 21, 12, 21); path.close(); break;
                case STAR: p.setStyle(Paint.Style.FILL); path.moveTo(12, 2); path.lineTo(14.9f, 8.6f); path.lineTo(22, 9.2f); path.lineTo(16.6f, 13.9f); path.lineTo(18.2f, 21);
                    path.lineTo(12, 17.3f); path.lineTo(5.8f, 21); path.lineTo(7.4f, 13.9f); path.lineTo(2, 9.2f); path.lineTo(9.1f, 8.6f); path.close(); break;
                case SKULL: path.addCircle(12, 13, 4, Path.Direction.CW); path.moveTo(12, 9); path.lineTo(12, 5); path.moveTo(8, 11); path.lineTo(4, 8); path.moveTo(16, 11); path.lineTo(20, 8);
                    path.moveTo(8, 15); path.lineTo(4, 17); path.moveTo(16, 15); path.lineTo(20, 17); path.moveTo(10, 18); path.lineTo(8, 21); path.moveTo(14, 18); path.lineTo(16, 21); break;
                case GIFT: path.addRect(4, 12, 20, 21, Path.Direction.CW); path.addRect(2, 7, 22, 12, Path.Direction.CW); path.moveTo(12, 21); path.lineTo(12, 7);
                    path.moveTo(12, 7); path.cubicTo(12, 7, 11, 2, 7.5f, 2); path.cubicTo(5.5f, 2, 5.5f, 7, 7.5f, 7); path.moveTo(12, 7); path.cubicTo(12, 7, 13, 2, 16.5f, 2); path.cubicTo(18.5f, 2, 18.5f, 7, 16.5f, 7); break;
                case LEAF: p.setStyle(Paint.Style.FILL); path.moveTo(5, 19); path.cubicTo(4, 10, 10, 4, 20, 4); path.cubicTo(20, 14, 14, 20, 5, 19); path.close();
                    c.drawPath(path, p); path.reset(); p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(1.6f); p.setColor(0x8C0E1117); c.drawLine(6.5f, 17.5f, 16.5f, 7.5f, p); p.setColor(color); break;
                case CHEVRON_RIGHT: path.moveTo(9, 6); path.lineTo(15, 12); path.lineTo(9, 18); break;
                case CHEVRON_DOWN: path.moveTo(6, 9); path.lineTo(12, 15); path.lineTo(18, 9); break;
                case CHEVRON_UP: path.moveTo(6, 15); path.lineTo(12, 9); path.lineTo(18, 15); break;
                case WARP: path.addCircle(12, 12, 4, Path.Direction.CW); path.moveTo(12, 3); path.lineTo(12, 7); path.moveTo(12, 17); path.lineTo(12, 21); path.moveTo(3, 12); path.lineTo(7, 12); path.moveTo(17, 12); path.lineTo(21, 12); break;
                case RUPEE: p.setStyle(Paint.Style.FILL); path.moveTo(12, 1); path.lineTo(21, 6.5f); path.lineTo(21, 17.5f); path.lineTo(12, 23); path.lineTo(3, 17.5f); path.lineTo(3, 6.5f); path.close(); break;
                case BOLT: path.moveTo(7, 3); path.lineTo(17, 3); path.lineTo(15, 9); path.lineTo(19, 11); path.lineTo(10, 21); path.lineTo(12, 13); path.lineTo(8, 11); path.close(); break;
                case BOMB: path.addCircle(11, 14, 7, Path.Direction.CW); path.moveTo(15, 8); path.lineTo(18, 5); path.lineTo(20, 6); break;
            }
            c.drawPath(path, p);
            c.restore();
        }
    }

    /** Wraps its children onto new lines (note tags, song keys). */
    static final class FlowLayout extends android.view.ViewGroup {
        private final int gap;
        FlowLayout(Context c, int gap) { super(c); this.gap = gap; }
        @Override protected void onMeasure(int ws, int hs) {
            int maxW = MeasureSpec.getSize(ws), x = 0, y = 0, lineH = 0;
            for (int i = 0; i < getChildCount(); i++) {
                View v = getChildAt(i);
                android.view.ViewGroup.LayoutParams lp = v.getLayoutParams();
                v.measure(lp.width > 0 ? MeasureSpec.makeMeasureSpec(lp.width, MeasureSpec.EXACTLY) : MeasureSpec.makeMeasureSpec(maxW, MeasureSpec.AT_MOST),
                          lp.height > 0 ? MeasureSpec.makeMeasureSpec(lp.height, MeasureSpec.EXACTLY) : MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
                if (x > 0 && x + v.getMeasuredWidth() > maxW) { x = 0; y += lineH + gap; lineH = 0; }
                x += v.getMeasuredWidth() + gap;
                lineH = Math.max(lineH, v.getMeasuredHeight());
            }
            setMeasuredDimension(maxW, y + lineH);
        }
        @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
            int maxW = r - l, x = 0, y = 0, lineH = 0;
            for (int i = 0; i < getChildCount(); i++) {
                View v = getChildAt(i);
                if (x > 0 && x + v.getMeasuredWidth() > maxW) { x = 0; y += lineH + gap; lineH = 0; }
                v.layout(x, y, x + v.getMeasuredWidth(), y + v.getMeasuredHeight());
                x += v.getMeasuredWidth() + gap;
                lineH = Math.max(lineH, v.getMeasuredHeight());
            }
        }
    }

    final class ProgressBarView extends View {
        private final float frac; private final int fill, track; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final RectF rc = new RectF();
        ProgressBarView(Context c, float frac, int fill, int track) { super(c); this.frac = Math.max(0f, Math.min(1f, frac)); this.fill = fill; this.track = track; }
        @Override protected void onDraw(Canvas c) {
            float h = getHeight(), r = h / 2f;
            rc.set(0, 0, getWidth(), h); p.setColor(track); c.drawRoundRect(rc, r, r, p);
            if (frac > 0) { rc.set(0, 0, Math.max(h, getWidth() * frac), h); p.setColor(fill); c.drawRoundRect(rc, r, r, p); }
        }
    }

    final class RingView extends View {
        private final float frac; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final RectF rc = new RectF();
        RingView(Context c, float frac) { super(c); this.frac = frac; setContentDescription(Math.round(frac * 100) + " percent complete"); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), sw = w * 0.1f;
            rc.set(sw / 2, sw / 2, w - sw / 2, w - sw / 2);
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(sw); p.setStrokeCap(Paint.Cap.ROUND);
            p.setColor(GOLD_LINE); c.drawArc(rc, 0, 360, false, p);
            p.setColor(ACCENT_GOLD); if (frac > 0) c.drawArc(rc, -90, Math.max(2f, 360f * frac), false, p);
            p.setStyle(Paint.Style.FILL); p.setColor(TEXT_MAIN); p.setTextAlign(Paint.Align.CENTER); p.setTextSize(w * 0.24f);
            p.setTypeface(art != null && art.bold != null ? art.bold : Typeface.DEFAULT_BOLD);
            c.drawText(Math.round(frac * 100) + "%", w / 2, w / 2 + w * 0.085f, p);
        }
    }

    /** The Skulltula reward track: a line through the reward counts, done ones filled gold. */
    final class RewardTrack extends View {
        private final int have; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        RewardTrack(Context c, int have) { super(c); this.have = have; }
        @Override protected void onDraw(Canvas c) {
            CompanionData.Milestone[] ms = CompanionData.SKULLTULA_MILESTONES;
            int n = ms.length; if (n == 0) return;
            float w = getWidth(), cw = w / n, r = mp(13), cy = r + mp(1);
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(mp(3)); p.setStrokeCap(Paint.Cap.ROUND);
            p.setColor(0xFF6B4F2B); c.drawLine(cw / 2, cy, w - cw / 2, cy, p);
            int lastDone = -1; for (int i = 0; i < n; i++) if (have >= ms[i].count) lastDone = i;
            if (lastDone > 0) { p.setColor(ACCENT_GOLD); c.drawLine(cw / 2, cy, cw / 2 + cw * lastDone, cy, p); }
            for (int i = 0; i < n; i++) {
                float cx = cw / 2 + cw * i;
                boolean d = have >= ms[i].count;
                p.setStyle(Paint.Style.FILL); p.setColor(d ? ACCENT_GOLD : CARD); c.drawCircle(cx, cy, r, p);
                if (!d) { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(mp(2)); p.setColor(0xFF8A6C42); c.drawCircle(cx, cy, r - mp(1), p); }
                else { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(mp(3)); p.setColor(0xFF16120A); c.drawLine(cx - r * 0.4f, cy, cx - r * 0.1f, cy + r * 0.32f, p); c.drawLine(cx - r * 0.1f, cy + r * 0.32f, cx + r * 0.45f, cy - r * 0.35f, p); }
                p.setStyle(Paint.Style.FILL); p.setTextAlign(Paint.Align.CENTER);
                p.setTypeface(art != null && art.bold != null ? art.bold : Typeface.DEFAULT_BOLD); p.setTextSize(mpt(13)); p.setColor(TEXT_MAIN);
                c.drawText(String.valueOf(ms[i].count), cx, cy + r + mp(18), p);
                p.setTypeface(art != null && art.text != null ? art.text : Typeface.DEFAULT); p.setTextSize(mpt(art != null ? 12 : 11)); p.setColor(MUTED_HI);
                String lb = d || guide.level == OotGuide.FULL ? ms[i].reward.replaceAll("\\s*\\(.*\\)", "") : "?";
                String[] words = lb.split(" ");
                String l1 = "", l2 = "";
                for (String wd : words) { if (p.measureText(l1 + " " + wd) < cw - mp(4) && l2.isEmpty()) l1 = l1.isEmpty() ? wd : l1 + " " + wd; else l2 = l2.isEmpty() ? wd : l2 + " " + wd; }
                c.drawText(l1, cx, cy + r + mp(34), p);
                if (!l2.isEmpty()) c.drawText(l2, cx, cy + r + mp(48), p);
            }
        }
    }

    /** Faint gold contour lines (pattern 0) or staff lines with notes (pattern 1) behind a page header. */
    final class HeaderArt extends View {
        private final int pattern; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path();
        HeaderArt(Context c, int pattern) { super(c); this.pattern = pattern; setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), k = w / 540f;
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(Math.max(1f, k)); p.setColor(0x1AE5BD57);
            if (pattern == 1) {
                for (int i = 0; i < 5; i++) { float y = h * (0.31f + i * 0.125f); c.drawLine(w * 0.37f, y, w, y, p); }
                p.setStyle(Paint.Style.FILL); p.setColor(0x1FE5BD57);
                float[][] notes = {{300, 66}, {360, 54}, {420, 42}, {480, 54}};
                for (float[] n : notes) c.drawOval(new RectF((n[0] - 6) * k, h * (n[1] - 4.5f) / 96f, (n[0] + 6) * k, h * (n[1] + 4.5f) / 96f), p);
                return;
            }
            // (build 679) a nod to Alpine: two faint mountain ridges with snow on the peaks, to the right of the title
            float[][] far = {{200, 96}, {250, 58}, {282, 70}, {330, 30}, {372, 62}, {410, 44}, {462, 74}, {505, 40}, {540, 60}};
            float[][] near = {{230, 96}, {290, 72}, {338, 84}, {396, 50}, {446, 80}, {500, 62}, {540, 78}};
            p.setColor(0x14E5BD57);
            p.setStyle(Paint.Style.FILL);
            path.reset();
            path.moveTo(far[0][0] * k, h);
            for (float[] pt : far) path.lineTo(pt[0] * k, h * pt[1] / 96f);
            path.lineTo(w, h);
            path.close();
            c.drawPath(path, p);
            p.setColor(0x1CE5BD57);
            path.reset();
            path.moveTo(near[0][0] * k, h);
            for (float[] pt : near) path.lineTo(pt[0] * k, h * pt[1] / 96f);
            path.lineTo(w, h);
            path.close();
            c.drawPath(path, p);
            p.setColor(0x33F5F3EC);   // snow caps on the two highest peaks
            for (int[] pk : new int[][]{{3, 1}, {7, 1}}) {
                float[] a0 = far[pk[0] - 1], a1 = far[pk[0]], a2 = far[pk[0] + 1];
                path.reset();
                path.moveTo(a1[0] * k, h * a1[1] / 96f);
                path.lineTo((a1[0] + (a0[0] - a1[0]) * 0.3f) * k, h * (a1[1] + (a0[1] - a1[1]) * 0.3f) / 96f);
                path.lineTo(a1[0] * k, h * (a1[1] + 6) / 96f);
                path.lineTo((a1[0] + (a2[0] - a1[0]) * 0.3f) * k, h * (a1[1] + (a2[1] - a1[1]) * 0.3f) / 96f);
                path.close();
                c.drawPath(path, p);
            }
        }
    }

    /** Actual Child/Adult remake Hyrule map with pinch-zoom, drag-pan, and clean interactive overlays. */
    private final class OverworldMapView extends View {
        private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint ringPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint labelPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF dstRect = new RectF();
        private final RectF oval = new RectF();

        private Bitmap adultBmp;
        private Bitmap childBmp;
        private float scale = 1.0f;
        private float panX = 0f, panY = 0f;
        private float downX = 0f, downY = 0f, lastX = 0f, lastY = 0f;
        private boolean dragging = false;
        private long lastTapMs = 0L;
        private final ScaleGestureDetector scaleDetector;

        OverworldMapView(Context ctx) {
            super(ctx);
            ringPaint.setStyle(Paint.Style.STROKE);
            pillPaint.setColor(0xE6241810);

            labelPaint.setColor(ACCENT_CYAN);
            labelPaint.setTextSize(spt(9.5f));
            labelPaint.setTextAlign(Paint.Align.CENTER);
            labelPaint.setTypeface(Typeface.DEFAULT_BOLD);

            scaleDetector = new ScaleGestureDetector(ctx, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
                @Override public boolean onScale(ScaleGestureDetector d) {
                    float prev = scale;
                    scale = Math.max(1.0f, Math.min(3.5f, scale * d.getScaleFactor()));
                    if (scale == 1.0f) { panX = 0f; panY = 0f; }
                    else {
                        float fx = d.getFocusX(), fy = d.getFocusY();
                        float ratio = scale / prev;
                        panX = fx - (fx - panX) * ratio;
                        panY = fy - (fy - panY) * ratio;
                        clampPan();
                    }
                    invalidate();
                    return true;
                }
            });
        }

        private Bitmap activeBitmap() {
            if (areaMapMode) return areaMapBmp;
            if (adultTimeline) {
                if (adultBmp == null) adultBmp = BitmapFactory.decodeResource(getResources(), R.drawable.companion_map_adult);
                return adultBmp;
            } else {
                if (childBmp == null) childBmp = BitmapFactory.decodeResource(getResources(), R.drawable.companion_map_child);
                return childBmp;
            }
        }

        private void computeDstRect(Bitmap bmp, int w, int h) {
            if (bmp == null || bmp.getWidth() <= 0 || bmp.getHeight() <= 0) {
                dstRect.set(0, 0, w, h);
                return;
            }
            float bw = bmp.getWidth(), bh = bmp.getHeight();
            // Fill the available canvas cleanly without tiny margins
            float s = Math.min(w / bw, h / bh);
            float dw = bw * s, dh = bh * s;
            float ox = (w - dw) * 0.5f, oy = (h - dh) * 0.5f;
            dstRect.set(ox, oy, ox + dw, oy + dh);
        }

        void zoomBy(float factor) {
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float prev = scale;
            scale = Math.max(1.0f, Math.min(4.0f, scale * factor));
            if (scale <= 1.02f) { scale = 1.0f; panX = 0f; panY = 0f; }
            else {
                float cx = w * 0.5f, cy = h * 0.5f;
                float ratio = scale / prev;
                panX = cx - (cx - panX) * ratio;
                panY = cy - (cy - panY) * ratio;
                clampPan();
            }
            invalidate();
        }

        void resetZoom() {
            scale = 1.0f; panX = 0f; panY = 0f;
            invalidate();
        }

        void centerOnRegion(String regionId, float targetScale) {
            CompanionData.Region r = CompanionData.regionById(regionId);
            int w = getWidth(), h = getHeight();
            if (r == null || w <= 0 || h <= 0) return;
            computeDstRect(activeBitmap(), w, h);
            scale = Math.max(1.0f, Math.min(4.0f, targetScale));
            float rx = mapX(r.x), ry = mapY(r.y);
            panX = w * 0.5f - rx * scale;
            panY = h * 0.5f - ry * scale;
            clampPan();
            invalidate();
        }

        private void clampPan() {
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            float minX = w * (1f - scale);
            float minY = h * (1f - scale);
            panX = Math.max(minX, Math.min(0f, panX));
            panY = Math.max(minY, Math.min(0f, panY));
        }

        private float mapX(float nx) { return dstRect.left + nx * dstRect.width(); }
        private float mapY(float ny) { return dstRect.top + ny * dstRect.height(); }

        @Override protected void onDraw(Canvas c) {
            super.onDraw(c);
            labelPaint.setTextSize(spt(9.5f));   // (the player's text size, which can change while the view lives)
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;

            c.drawColor(BG_ROOT);
            Bitmap bmp = activeBitmap();
            computeDstRect(bmp, w, h);

            c.save();
            c.translate(panX, panY);
            c.scale(scale, scale);

            if (bmp != null) c.drawBitmap(bmp, null, dstRect, bmpPaint);

            // Draw timeline-accurate interactive overlays on World Map, or live Link cursor + trail on Area Map
            float invS = 1f / (float) Math.sqrt(scale);
            int activeEra = adultTimeline ? CompanionData.ERA_ADULT : CompanionData.ERA_CHILD;
            if (!areaMapMode) {
                for (CompanionData.Region r : CompanionData.REGIONS) {
                    if ((r.worldEra & activeEra) == 0) continue;
                    float px = mapX(r.x);
                    float py = mapY(r.y);
                    boolean sel = r.id.equals(selectedRegionId);
                    boolean here = r.id.equals(liveRegionId);
                    boolean complete = isRegionComplete(r.id, activeEra);

                    if (here) {
                        fillPaint.setColor(0x4422D3EE);
                        c.drawCircle(px, py, dp(14) * invS, fillPaint);
                        ringPaint.setColor(ACCENT_CYAN);
                        ringPaint.setStrokeWidth(dp(2) * invS);
                        c.drawCircle(px, py, dp(10) * invS, ringPaint);
                    }
                    if (sel) {
                        ringPaint.setColor(Color.WHITE);
                        ringPaint.setStrokeWidth(dp(2) * invS);
                        c.drawCircle(px, py, dp(12) * invS, ringPaint);
                    }
                    if (complete) {
                        fillPaint.setColor(BG_ROOT);
                        c.drawCircle(px + dp(10) * invS, py - dp(6) * invS, dp(6) * invS, fillPaint);
                        fillPaint.setColor(ACCENT_DONE);
                        c.drawCircle(px + dp(10) * invS, py - dp(6) * invS, dp(4) * invS, fillPaint);
                    } else {
                        int dotCol = regionRemainingColor(r.id, activeEra);
                        if (dotCol != 0) {
                            fillPaint.setColor(BG_ROOT);
                            c.drawCircle(px + dp(10) * invS, py - dp(6) * invS, dp(6) * invS, fillPaint);
                            fillPaint.setColor(dotCol);
                            c.drawCircle(px + dp(10) * invS, py - dp(6) * invS, dp(4) * invS, fillPaint);
                        }
                    }
                }
            } else {
                // In-Game Area Map mode: render crisp RomFS pins + exact MapCaptureInfo Link pointer
                if (bmp != null && !bmp.isRecycled() && selectedRegionId != null) {
                    drawRomfsPinsLayer(c, dstRect, scale, selectedRegionId, fillPaint, ringPaint);
                }
                if ((liveUvOk || (livePosOk && (mapProjOk || areaBoundsInit)))
                        && selectedRegionId != null && selectedRegionId.equals(liveRegionId)) {
                    float lx, ly, useYaw;
                    float mapAspect = (bmp != null && !bmp.isRecycled() && bmp.getHeight() > 0)
                            ? ((float) bmp.getWidth() / (float) bmp.getHeight()) : 1.0f;
                    String curBanc = regionToRomfsBanc(selectedRegionId, adultTimeline);
                    boolean haveExactProj = (livePosOk && mapProjOk && curBanc != null && curBanc.equals(romfsPinsBanc));
                    boolean useUv = liveUvOk;
                    float uConv = drawUvInit ? drawU : liveU;
                    float vConv = 0.5f + ((drawUvInit ? drawV : liveV) - 0.5f) * mapAspect;
                    if (useUv && haveExactProj) {
                        float projU = 0.5f + ((drawPosInit ? drawX : liveX) - mapProjCx) / mapProjW;
                        float projV = 0.5f + ((drawPosInit ? drawZ : liveZ) - mapProjCz) / mapProjH;
                        if (Math.hypot(uConv - projU, vConv - projV) > 0.14f) useUv = false;
                    }
                    if (useUv) {
                        if (uvTrailCount > 1) {
                            ringPaint.setColor(0x88F6D78B);
                            ringPaint.setStrokeWidth(dp(2) * invS);
                            Path tp = new Path();
                            for (int i = 0; i < uvTrailCount; i++) {
                                float tu = uvTrailU[i];
                                float tv = 0.5f + (uvTrailV[i] - 0.5f) * mapAspect;
                                float tx = mapX(Math.max(0.01f, Math.min(0.99f, tu)));
                                float ty = mapY(Math.max(0.01f, Math.min(0.99f, tv)));
                                if (i == 0) tp.moveTo(tx, ty); else tp.lineTo(tx, ty);
                            }
                            c.drawPath(tp, ringPaint);
                        }
                        lx = mapX(Math.max(0.01f, Math.min(0.99f, uConv)));
                        ly = mapY(Math.max(0.01f, Math.min(0.99f, vConv)));
                        useYaw = drawUvInit ? drawUvYaw : liveUvYaw;
                    } else if (haveExactProj) {
                        if (trailCount > 1) {
                            ringPaint.setColor(0x88F6D78B);
                            ringPaint.setStrokeWidth(dp(2) * invS);
                            Path tp = new Path();
                            for (int i = 0; i < trailCount; i++) {
                                float tu = 0.5f + (trailX[i] - mapProjCx) / mapProjW;
                                float tv = 0.5f + (trailZ[i] - mapProjCz) / mapProjH;
                                float tx = mapX(Math.max(0.01f, Math.min(0.99f, tu)));
                                float ty = mapY(Math.max(0.01f, Math.min(0.99f, tv)));
                                if (i == 0) tp.moveTo(tx, ty); else tp.lineTo(tx, ty);
                            }
                            c.drawPath(tp, ringPaint);
                        }
                        float lu = 0.5f + ((drawPosInit ? drawX : liveX) - mapProjCx) / mapProjW;
                        float lv = 0.5f + ((drawPosInit ? drawZ : liveZ) - mapProjCz) / mapProjH;
                        lx = mapX(Math.max(0.01f, Math.min(0.99f, lu)));
                        ly = mapY(Math.max(0.01f, Math.min(0.99f, lv)));
                        useYaw = drawPosInit ? drawYaw : liveYaw;
                    } else {
                        float spanX = Math.max(40f, areaMaxX - areaMinX);
                        float spanZ = Math.max(40f, areaMaxZ - areaMinZ);
                        float span = Math.max(spanX, spanZ);
                        float midX = (areaMinX + areaMaxX) * 0.5f;
                        float midZ = (areaMinZ + areaMaxZ) * 0.5f;
                        if (trailCount > 1) {
                            ringPaint.setColor(0x88F6D78B);
                            ringPaint.setStrokeWidth(dp(2) * invS);
                            Path tp = new Path();
                            for (int i = 0; i < trailCount; i++) {
                                float nx = 0.5f + ((trailX[i] - midX) / span) * 0.72f;
                                float ny = 0.5f + ((trailZ[i] - midZ) / span) * 0.72f;
                                float tx = mapX(Math.max(0.08f, Math.min(0.92f, nx)));
                                float ty = mapY(Math.max(0.08f, Math.min(0.92f, ny)));
                                if (i == 0) tp.moveTo(tx, ty); else tp.lineTo(tx, ty);
                            }
                            c.drawPath(tp, ringPaint);
                        }
                        float lnx = 0.5f + ((liveX - midX) / span) * 0.72f;
                        float lny = 0.5f + ((liveZ - midZ) / span) * 0.72f;
                        lx = mapX(Math.max(0.08f, Math.min(0.92f, lnx)));
                        ly = mapY(Math.max(0.08f, Math.min(0.92f, lny)));
                        useYaw = liveYaw;
                    }
                    float pulse = 1.0f + 0.25f * (float) Math.sin(pulseTick * 0.45);

                    fillPaint.setColor(0x4422D3EE);
                    c.drawCircle(lx, ly, dp(14) * invS * pulse, fillPaint);

                    c.save();
                    c.translate(lx, ly);
                    c.rotate((float) Math.toDegrees(useYaw));
                    float sz = dp(9) * invS;
                    Path arrow = new Path();
                    arrow.moveTo(0f, -sz * 1.25f);
                    arrow.lineTo(sz * 0.85f, sz * 0.9f);
                    arrow.lineTo(0f, sz * 0.45f);
                    arrow.lineTo(-sz * 0.85f, sz * 0.9f);
                    arrow.close();
                    fillPaint.setColor(0xFF0B0E14);
                    ringPaint.setColor(0xFF0B0E14);
                    ringPaint.setStrokeWidth(dp(3) * invS);
                    c.drawPath(arrow, ringPaint);
                    fillPaint.setColor(ACCENT_CYAN);
                    c.drawPath(arrow, fillPaint);
                    c.restore();
                }
            }
            c.restore();

            if (areaMapMode && bmp == null) {
                String msg = areaMapLoading ? "Extracting in-game map from RomFS\u2026"
                        : (areaMapError != null ? areaMapError : "No in-game map available");
                float tw = labelPaint.measureText(msg);
                float cx = w * 0.5f, cy = h * 0.5f;
                oval.set(cx - tw * 0.5f - dp(12), cy - dp(14), cx + tw * 0.5f + dp(12), cy + dp(14));
                c.drawRoundRect(oval, dp(10), dp(10), pillPaint);
                labelPaint.setColor(areaMapLoading ? ACCENT_CYAN : ACCENT_GOLD);
                c.drawText(msg, cx, cy + dp(4), labelPaint);
            }

            if (scale > 1.05f) {
                String zt = String.format("%.1fx (2x tap reset)", scale);
                float tw = labelPaint.measureText(zt);
                oval.set(dp(8), dp(40), dp(20) + tw, dp(57));
                c.drawRoundRect(oval, dp(8), dp(8), pillPaint);
                labelPaint.setColor(ACCENT_CYAN);
                c.drawText(zt, dp(14) + tw * 0.5f, dp(52), labelPaint);
            }

            if (areaMapMode && selectedRomfsPin != null && selectedRegionId != null) {
                String flTag = selectedRomfsPin.floor >= 0 ? (" \u2022 " + floorLabel(selectedRomfsPin.floor)) : "";
                String stTag = selectedRomfsPin.done == 1 ? " \u2022 \u2713 Collected"
                        : (selectedRomfsPin.done == 0 ? " \u2022 Remaining" : "");
                String lbl = romfsPinLabel(selectedRomfsPin, selectedRegionId) + flTag + stTag;
                float tw = Math.min(w - dp(24), labelPaint.measureText(lbl) + dp(16));
                oval.set(dp(8), h - dp(26), dp(8) + tw, h - dp(6));
                c.drawRoundRect(oval, dp(8), dp(8), pillPaint);
                ringPaint.setColor(selectedRomfsPin.done == 1 ? ACCENT_DONE : pinAccentColor(selectedRomfsPin));
                ringPaint.setStrokeWidth(dp(1));
                c.drawRoundRect(oval, dp(8), dp(8), ringPaint);
                labelPaint.setColor(selectedRomfsPin.done == 1 ? ACCENT_DONE : TEXT_MAIN);
                c.drawText(lbl, oval.centerX(), h - dp(12), labelPaint);
            }
        }

        private boolean isRegionComplete(String regionId, int activeEra) {
            int tot = 0, rem = 0;
            for (CompanionData.Item it : CompanionData.SKULLTULAS) {
                if (it.regionId.equals(regionId) && (it.era & activeEra) != 0) { tot++; if (!isDone(it.id)) rem++; }
            }
            for (CompanionData.Item it : CompanionData.HEART_PIECES) {
                if (it.regionId.equals(regionId) && (it.era & activeEra) != 0) { tot++; if (!isDone(it.id)) rem++; }
            }
            return tot > 0 && rem == 0;
        }

        private int regionRemainingColor(String regionId, int activeEra) {
            int skRem = 0, hpRem = 0;
            for (CompanionData.Item it : CompanionData.SKULLTULAS) {
                if (it.regionId.equals(regionId) && (it.era & activeEra) != 0 && !isDone(it.id)) skRem++;
            }
            for (CompanionData.Item it : CompanionData.HEART_PIECES) {
                if (it.regionId.equals(regionId) && (it.era & activeEra) != 0 && !isDone(it.id)) hpRem++;
            }
            if (skRem > 0 && hpRem > 0) return ACCENT_BOTH;
            if (skRem > 0) return ACCENT_GOLD;
            if (hpRem > 0) return ACCENT_HEART;
            return 0;
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            scaleDetector.onTouchEvent(e);
            int action = e.getActionMasked();
            if (action == MotionEvent.ACTION_DOWN) {
                downX = lastX = e.getX();
                downY = lastY = e.getY();
                dragging = false;
                return true;
            }
            if (action == MotionEvent.ACTION_MOVE && !scaleDetector.isInProgress() && scale > 1.01f) {
                float dx = e.getX() - lastX;
                float dy = e.getY() - lastY;
                if (Math.hypot(e.getX() - downX, e.getY() - downY) > dp(6)) dragging = true;
                if (dragging) {
                    panX += dx;
                    panY += dy;
                    clampPan();
                    invalidate();
                }
                lastX = e.getX();
                lastY = e.getY();
                return true;
            }
            if (action == MotionEvent.ACTION_UP && !dragging && !scaleDetector.isInProgress()) {
                long now = System.currentTimeMillis();
                if (now - lastTapMs < 280L) {
                    if (scale > 1.05f) {
                        scale = 1.0f; panX = 0f; panY = 0f;
                    } else {
                        scale = 2.0f;
                        panX = e.getX() - e.getX() * scale;
                        panY = e.getY() - e.getY() * scale;
                        clampPan();
                    }
                    lastTapMs = 0L;
                    invalidate();
                    return true;
                }
                lastTapMs = now;
                int w = getWidth(), h = getHeight();
                if (w <= 0 || h <= 0) return true;
                computeDstRect(activeBitmap(), w, h);
                float tx = (e.getX() - panX) / scale;
                float ty = (e.getY() - panY) / scale;
                if (areaMapMode) {
                    if (!romfsPins.isEmpty() && dstRect.width() > 10f && selectedRegionId != null) {
                        float bestD = dp(18) / (float) Math.sqrt(scale);
                        RomfsPin hit = null;
                        int n = computePinLayout(dstRect, scale, selectedRegionId);
                        for (int i = 0; i < n; i++) {
                            float d = (float) Math.hypot(tx - layDrawX[i], ty - layDrawY[i]);
                            if (d < bestD) { bestD = d; hit = layPins[i]; }
                        }
                        selectedRomfsPin = (hit != null && hit == selectedRomfsPin) ? null : hit;
                        invalidate();
                        radarView.invalidate();
                    }
                    return true;
                }
                CompanionData.Region best = null;
                float bestDist = (dp(32) / scale);
                bestDist *= bestDist;
                int activeEra = adultTimeline ? CompanionData.ERA_ADULT : CompanionData.ERA_CHILD;
                for (CompanionData.Region r : CompanionData.REGIONS) {
                    if ((r.worldEra & activeEra) == 0) continue;
                    float dx = tx - mapX(r.x);
                    float dy = ty - mapY(r.y);
                    float d2 = dx * dx + dy * dy;
                    if (d2 < bestDist) {
                        bestDist = d2;
                        best = r;
                    }
                }
                if (best != null) {
                    selectedRegionId = best.id;
                    updateRegionCard();
                    invalidate();
                }
            }
            return true;
        }
    }

    /**
     * Pure RomFS in-game Area/Dungeon Map view (zero 3D gameplay background) with pinch-zoom,
     * drag-pan, live Link directional arrow + 44-degree FOV cone, and 1-tap return to live area.
     */
    private final class LiveRomfsMapView extends View {
        private final Paint bmpPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint borderPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint fillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint ringPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pillPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint gridPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF dstRect = new RectF();
        private final RectF badgeRect = new RectF();
        private final RectF topBadgeTouchRect = new RectF();
        private final RectF pillSkRect = new RectF();
        private final RectF pillHpRect = new RectF();
        private final RectF pillUpRect = new RectF();
        private final RectF pillChestRect = new RectF();
        private final RectF pillHideDoneRect = new RectF();
        private final RectF pillFloorRect = new RectF();
        private final RectF pinCalloutRect = new RectF();
        private final RectF pinCalloutCloseRect = new RectF();
        private final Paint subTextPaint = new Paint(Paint.ANTI_ALIAS_FLAG);

        private float scale = 1.0f, panX = 0f, panY = 0f;
        boolean chromeless = false, simpleStyle = false;   // (build 676) the shell draws the area name and compass; Simple: no map picture
        int bottomInset = 0;                               // (build 676) the filter pills stay above the shell's card
        private float lastLinkX = -1f, lastLinkY = -1f;    // Link's point on the unzoomed map, for Follow
        private boolean offMapNote = false;                // (build 677) Link's point lies outside this map: no pointer, a note instead

        private void drawCenterNote(Canvas c, int w, int h, String title, String sub) {
            Paint tp = new Paint(Paint.ANTI_ALIAS_FLAG);
            tp.setTextAlign(Paint.Align.CENTER);
            tp.setColor(dark ? 0xFFF9EED6 : INK);
            tp.setTypeface(art != null && art.title != null ? art.title : Typeface.create(Typeface.SERIF, Typeface.NORMAL));
            tp.setTextSize(mpt(28));
            float cy = (h - bottomInset) * 0.5f + mp(20);
            c.drawText(title, w * 0.5f, cy, tp);
            if (!sub.isEmpty()) {
                tp.setTypeface(art != null && art.text != null ? art.text : Typeface.DEFAULT);
                tp.setTextSize(mpt(16));
                tp.setColor(dark ? 0xFFCDB790 : 0xFF5A3816);
                c.drawText(sub, w * 0.5f, cy + mp(30), tp);
            }
        }
        private float downX = 0f, downY = 0f, lastX = 0f, lastY = 0f;
        private boolean dragging = false;
        private long lastTapMs = 0L;
        private final ScaleGestureDetector scaleDetector;

        LiveRomfsMapView(Context ctx) {
            super(ctx);
            borderPaint.setColor(STROKE_DIM);
            borderPaint.setStyle(Paint.Style.STROKE);
            borderPaint.setStrokeWidth(dp(1));

            ringPaint.setStyle(Paint.Style.STROKE);
            pillPaint.setColor(0xE6241810);

            textPaint.setColor(ACCENT_CYAN);
            textPaint.setTextSize(spt(10.5f));
            textPaint.setTypeface(Typeface.DEFAULT_BOLD);

            subTextPaint.setColor(TEXT_MUTED);
            subTextPaint.setTextSize(spt(9.2f));
            subTextPaint.setTypeface(Typeface.DEFAULT);

            gridPaint.setColor(0x2838D9F5);
            gridPaint.setStyle(Paint.Style.STROKE);
            gridPaint.setStrokeWidth(dp(1));

            scaleDetector = new ScaleGestureDetector(ctx, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
                @Override public boolean onScale(ScaleGestureDetector d) {
                    float prev = scale;
                    scale = Math.max(1.0f, Math.min(3.5f, scale * d.getScaleFactor()));
                    if (scale <= 1.02f) { scale = 1.0f; panX = 0f; panY = 0f; }
                    else {
                        float fx = d.getFocusX(), fy = d.getFocusY();
                        float ratio = scale / prev;
                        panX = fx - (fx - panX) * ratio;
                        panY = fy - (fy - panY) * ratio;
                        clampPan();
                    }
                    invalidate();
                    return true;
                }
            });
        }

        private void clampPan() {
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            panX = Math.max(w * (1f - scale), Math.min(0f, panX));
            panY = Math.max(h * (1f - scale), Math.min(0f, panY));
        }

        void zoomBy(float f) {
            float cx = getWidth() * 0.5f, cy = getHeight() * 0.5f, prev = scale;
            scale = Math.max(1.0f, Math.min(3.5f, scale * f));
            if (scale <= 1.02f) { scale = 1.0f; panX = 0f; panY = 0f; }
            else { float r = scale / prev; panX = cx - (cx - panX) * r; panY = cy - (cy - panY) * r; clampPan(); }
            invalidate();
        }

        void followLink() {
            if (lastLinkX < 0f) { scale = 1.0f; panX = 0f; panY = 0f; invalidate(); return; }
            scale = Math.max(scale, 2.0f);
            panX = getWidth() * 0.5f - lastLinkX * scale;
            panY = (getHeight() - bottomInset) * 0.5f - lastLinkY * scale;
            clampPan();
            invalidate();
        }

        private Bitmap fogBmp; private OotGuide.Fog fogShown; private int fogCells = -1;
        private final Paint fogPaint = new Paint(Paint.FILTER_BITMAP_FLAG);

        /** Where Link hasn't walked yet: dimmed, or hidden with No spoilers (black everywhere until build 772, which looked like a map that failed to load). Soft edges come from the small picture being stretched. */
        private void drawFog(Canvas c, OotGuide.Fog f, boolean hide) {
            int n = f.on.cardinality() * 2 + (hide ? 1 : 0);
            if (fogBmp == null || fogShown != f || fogCells != n) {
                int veil = OotGuide.fogColor(BG_ROOT, hide); int[] px = new int[OotGuide.FOG_W * OotGuide.FOG_H]; for (int i = 0; i < px.length; i++) px[i] = f.on.get(i) ? veil & 0xFFFFFF : veil;
                if (fogBmp == null) fogBmp = Bitmap.createBitmap(OotGuide.FOG_W, OotGuide.FOG_H, Bitmap.Config.ARGB_8888);
                fogBmp.setPixels(px, 0, OotGuide.FOG_W, 0, 0, OotGuide.FOG_W, OotGuide.FOG_H); fogShown = f; fogCells = n;
            }
            c.drawBitmap(fogBmp, null, dstRect, fogPaint);
        }

        private final RectF paperRect = new RectF(); private boolean dark = true; private Bitmap openBmp; private OotGuide.Fog openShown; private int openCells = -1;
        private final Paint openPaint = new Paint(Paint.FILTER_BITMAP_FLAG); { openPaint.setXfermode(new android.graphics.PorterDuffXfermode(android.graphics.PorterDuff.Mode.DST_IN)); }

        /** A floor's rooms: whole where Link has been, faint elsewhere (gone with No spoilers) */
        private void drawOpened(Canvas c, OotGuide.Fog f, boolean hide) {
            int n = f.on.cardinality() * 2 + (hide ? 1 : 0);
            if (openBmp == null || openShown != f || openCells != n) {
                int rest = hide ? 0 : 0x66000000; int[] px = new int[OotGuide.FOG_W * OotGuide.FOG_H]; for (int i = 0; i < px.length; i++) px[i] = f.on.get(i) ? 0xFF000000 : rest;
                if (openBmp == null) openBmp = Bitmap.createBitmap(OotGuide.FOG_W, OotGuide.FOG_H, Bitmap.Config.ARGB_8888);
                openBmp.setPixels(px, 0, OotGuide.FOG_W, 0, 0, OotGuide.FOG_W, OotGuide.FOG_H); openShown = f; openCells = n;
            }
            int l = c.saveLayer(dstRect, null); c.drawBitmap(floorMain, null, dstRect, bmpPaint); c.drawBitmap(openBmp, null, dstRect, openPaint); c.restoreToCount(l);
        }

        private void drawSimpleBase(Canvas c) {
            if (dark) { fillPaint.setColor(0xFF1C130C); c.drawRoundRect(dstRect, dp(6), dp(6), fillPaint); }
            ringPaint.setColor(dark ? 0x26C9A64A : 0x40704A22);
            ringPaint.setStrokeWidth(dp(1));
            float w = dstRect.width(), h = dstRect.height();
            Path pth = new Path();
            for (int i = 0; i < 9; i++) {
                float y = dstRect.top + h * (0.08f + i * 0.105f);
                pth.reset();
                pth.moveTo(dstRect.left, y);
                for (int s = 1; s <= 12; s++) {
                    float x = dstRect.left + w * s / 12f;
                    pth.lineTo(x, y + (float) Math.sin((s + i * 1.7) * 0.8) * h * 0.022f);
                }
                c.drawPath(pth, ringPaint);
            }
            if (dark) c.drawRoundRect(dstRect, dp(6), dp(6), borderPaint);
        }

        private void computeDst(Bitmap bmp, int w, int h) {
            if (bmp == null || bmp.getWidth() <= 0 || bmp.getHeight() <= 0) {
                dstRect.set(dp(4), dp(4), w - dp(4), h - dp(4));
                return;
            }
            float bw = bmp.getWidth(), bh = bmp.getHeight(), top = paper != null && chromeless ? mp(54) : 0, foot = paper != null && chromeless ? mp(80) : 0;   // (on the parchment the map keeps clear of what stands over it)
            float s = Math.min(w / bw, (h - top - foot) / bh);
            float dw = bw * s, dh = bh * s;
            float ox = (w - dw) * 0.5f, oy = top + (h - top - foot - dh) * 0.5f;
            dstRect.set(ox, oy, ox + dw, oy + dh);
        }

        @Override protected void onDraw(Canvas c) {
            super.onDraw(c);
            textPaint.setTextSize(spt(art != null ? 12 : 10.5f)); subTextPaint.setTextSize(spt(art != null ? 11 : 9.2f));   // (the player's text size)
            if (art != null && art.bold != null && textPaint.getTypeface() != art.bold) { textPaint.setTypeface(art.bold); subTextPaint.setTypeface(art.text); }
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;

            c.drawColor(BG_ROOT); final boolean ink = paper != null && chromeless; dark = !ink;
            if (ink) { c.save(); c.translate(panX, panY); c.scale(scale, scale); float k = Math.max(w / (float) paper.getWidth(), h / (float) paper.getHeight()), pw = paper.getWidth() * k, ph = paper.getHeight() * k; paperRect.set((w - pw) / 2, (h - ph) / 2, (w + pw) / 2, (h + ph) / 2); c.drawBitmap(paper, null, paperRect, bmpPaint); c.restore(); }
            if (chromeless && liveNoMap()) {   // (build 677) no map for the area Link is in: say so, draw no pointer on another area's map
                lastLinkX = -1f;
                drawCenterNote(c, w, h, "No map for this area", liveAreaRaw.isEmpty() ? "" : CompanionData.formatAreaLabel(liveAreaRaw));
                return;
            }
            Bitmap bmp = areaMapBmp;
            computeDst(bmp, w, h);
            boolean offMap = false;

            // Framed OLED map viewport with rounded clip and antique-gold hairline border
            Path clipPath = new Path();
            RectF frameRect = new RectF(dp(1), dp(1), w - dp(1), h - dp(1));
            clipPath.addRoundRect(frameRect, chromeless ? 0f : dp(10), chromeless ? 0f : dp(10), Path.Direction.CW);
            c.save();
            c.clipPath(clipPath);

            c.save();
            c.translate(panX, panY);
            c.scale(scale, scale);

            if (bmp != null && !bmp.isRecycled() && simpleStyle) {
                drawSimpleBase(c);
            } else if (bmp != null && !bmp.isRecycled()) {
                String at = activeLiveRegionId(); boolean fog = fogged(at), hide = guide.level == OotGuide.BLIND;
                if (floorMain != null) {   // a dungeon: the shadow of all its floors, this floor's shape, and its rooms where Link has been
                    if (ink) { bmpPaint.setAlpha(hide && fog ? 0 : 46); c.drawBitmap(bmp, null, dstRect, bmpPaint); }
                    if (floorBack != null && !(hide && fog)) { bmpPaint.setAlpha(ink ? 235 : 150); c.drawBitmap(floorBack, null, dstRect, bmpPaint); }
                    bmpPaint.setAlpha(255); if (!fog) c.drawBitmap(floorMain, null, dstRect, bmpPaint); else drawOpened(c, fogFor(at, shownFloor(at)), hide);
                } else {
                    bmpPaint.setAlpha(areaMapLoading ? 110 : 255);
                    c.drawBitmap(bmp, null, dstRect, bmpPaint);
                    bmpPaint.setAlpha(255);
                    if (fog && !ink) drawFog(c, fogFor(at, shownFloor(at)), hide);
                }
            } else if (!ink) {
                // Clean dark topographic compass grid for mapless areas (e.g. Lost Woods / Dream World)
                c.drawRoundRect(dstRect, dp(8), dp(8), borderPaint);
                float cx = dstRect.centerX(), cy = dstRect.centerY();
                float maxR = Math.min(dstRect.width(), dstRect.height()) * 0.42f;
                c.drawCircle(cx, cy, maxR, gridPaint);
                c.drawCircle(cx, cy, maxR * 0.65f, gridPaint);
                c.drawCircle(cx, cy, maxR * 0.30f, gridPaint);
                c.drawLine(dstRect.left + dp(12), cy, dstRect.right - dp(12), cy, gridPaint);
                c.drawLine(cx, dstRect.top + dp(12), cx, dstRect.bottom - dp(12), gridPaint);
            }

            // Exact RomFS collectible, Great Fairy, Upgrade & Dungeon Chest vector pins (decluttered + floor-aware)
            String rid = activeLiveRegionId();
            float invS = 1f / (float) Math.sqrt(scale);
            String curBanc = regionToRomfsBanc(rid, adultTimeline);
            boolean pinsMatch = curBanc != null && curBanc.equals(romfsPinsBanc) && !romfsPins.isEmpty();
            if (pinsMatch && bmp != null && !bmp.isRecycled()) {
                drawRomfsPinsLayer(c, dstRect, scale, rid, fillPaint, ringPaint);
            }

            // Live Link directional pointer + breadcrumb trail when viewing current live area
            // Uses exact 1:1 GPU minimap UV (mapped cleanly onto the 2000x1440 MapCaptureInfo canvas) when consistent
            // with live 3D MapCaptureInfo projection, seamlessly switching to exact 60 FPS MapCaptureInfo projection
            // on Sacred Forest Meadow, all dungeons, interiors, and warp frames.
            if ((liveUvOk || (livePosOk && (mapProjOk || areaBoundsInit))) && rid != null && rid.equals(liveRegionId)) {
                float lx, ly, useYaw;
                float mapAspect = (bmp != null && !bmp.isRecycled() && bmp.getHeight() > 0)
                        ? ((float) bmp.getWidth() / (float) bmp.getHeight()) : 1.0f;
                boolean haveExactProj = (livePosOk && mapProjOk && curBanc != null && curBanc.equals(romfsPinsBanc));
                boolean useUv = liveUvOk;
                float uConv = drawUvInit ? drawU : liveU;
                float vConv = 0.5f + ((drawUvInit ? drawV : liveV) - 0.5f) * mapAspect;
                if (useUv && haveExactProj) {
                    float projU = 0.5f + ((drawPosInit ? drawX : liveX) - mapProjCx) / mapProjW;
                    float projV = 0.5f + ((drawPosInit ? drawZ : liveZ) - mapProjCz) / mapProjH;
                    if (Math.hypot(uConv - projU, vConv - projV) > 0.14f) useUv = false;
                }
                if (useUv) {
                    if (uvTrailCount > 1) {
                        ringPaint.setColor(dark ? 0x88F6D78B : 0x7A8A2A12);
                        ringPaint.setStrokeWidth(dp(2) * invS);
                        Path tp = new Path();
                        for (int i = 0; i < uvTrailCount; i++) {
                            float tu = uvTrailU[i];
                            float tv = 0.5f + (uvTrailV[i] - 0.5f) * mapAspect;
                            float tx = dstRect.left + Math.max(0.01f, Math.min(0.99f, tu)) * dstRect.width();
                            float ty = dstRect.top  + Math.max(0.01f, Math.min(0.99f, tv)) * dstRect.height();
                            if (i == 0) tp.moveTo(tx, ty); else tp.lineTo(tx, ty);
                        }
                        c.drawPath(tp, ringPaint);
                    }
                    offMap = uConv < -0.02f || uConv > 1.02f || vConv < -0.02f || vConv > 1.02f;
                    lx = dstRect.left + Math.max(0.01f, Math.min(0.99f, uConv)) * dstRect.width();
                    ly = dstRect.top  + Math.max(0.01f, Math.min(0.99f, vConv)) * dstRect.height();
                    useYaw = drawUvInit ? drawUvYaw : liveUvYaw;
                } else if (haveExactProj) {
                    if (trailCount > 1) {
                        ringPaint.setColor(dark ? 0x88F6D78B : 0x7A8A2A12);
                        ringPaint.setStrokeWidth(dp(2) * invS);
                        Path tp = new Path();
                        for (int i = 0; i < trailCount; i++) {
                            float tu = 0.5f + (trailX[i] - mapProjCx) / mapProjW;
                            float tv = 0.5f + (trailZ[i] - mapProjCz) / mapProjH;
                            float tx = dstRect.left + Math.max(0.01f, Math.min(0.99f, tu)) * dstRect.width();
                            float ty = dstRect.top  + Math.max(0.01f, Math.min(0.99f, tv)) * dstRect.height();
                            if (i == 0) tp.moveTo(tx, ty); else tp.lineTo(tx, ty);
                        }
                        c.drawPath(tp, ringPaint);
                    }
                    float lu = 0.5f + ((drawPosInit ? drawX : liveX) - mapProjCx) / mapProjW;
                    float lv = 0.5f + ((drawPosInit ? drawZ : liveZ) - mapProjCz) / mapProjH;
                    offMap = lu < -0.02f || lu > 1.02f || lv < -0.02f || lv > 1.02f;
                    lx = dstRect.left + Math.max(0.01f, Math.min(0.99f, lu)) * dstRect.width();
                    ly = dstRect.top  + Math.max(0.01f, Math.min(0.99f, lv)) * dstRect.height();
                    useYaw = drawPosInit ? drawYaw : liveYaw;
                } else {
                    float spanX = Math.max(40f, areaMaxX - areaMinX);
                    float spanZ = Math.max(40f, areaMaxZ - areaMinZ);
                    float span = Math.max(spanX, spanZ);
                    float midX = (areaMinX + areaMaxX) * 0.5f;
                    float midZ = (areaMinZ + areaMaxZ) * 0.5f;

                    if (trailCount > 1) {
                        ringPaint.setColor(dark ? 0x88F6D78B : 0x7A8A2A12);
                        ringPaint.setStrokeWidth(dp(2) * invS);
                        Path tp = new Path();
                        for (int i = 0; i < trailCount; i++) {
                            float nx = 0.5f + ((trailX[i] - midX) / span) * 0.72f;
                            float ny = 0.5f + ((trailZ[i] - midZ) / span) * 0.72f;
                            float tx = dstRect.left + Math.max(0.08f, Math.min(0.92f, nx)) * dstRect.width();
                            float ty = dstRect.top + Math.max(0.08f, Math.min(0.92f, ny)) * dstRect.height();
                            if (i == 0) tp.moveTo(tx, ty); else tp.lineTo(tx, ty);
                        }
                        c.drawPath(tp, ringPaint);
                    }

                    float lnx = 0.5f + (((drawPosInit ? drawX : liveX) - midX) / span) * 0.72f;
                    float lny = 0.5f + (((drawPosInit ? drawZ : liveZ) - midZ) / span) * 0.72f;
                    lx = dstRect.left + Math.max(0.08f, Math.min(0.92f, lnx)) * dstRect.width();
                    ly = dstRect.top + Math.max(0.08f, Math.min(0.92f, lny)) * dstRect.height();
                    useYaw = drawPosInit ? drawYaw : liveYaw;
                }
                float pulse = 1.0f + 0.25f * (float) Math.sin(pulseTick * 0.45);
                lastLinkX = lx; lastLinkY = ly;
                if (chromeless && offMap) { lastLinkX = -1f; offMapNote = true; } else offMapNote = false;
                if (!(chromeless && offMap)) {
                int linkCol = chromeless ? ACCENT_GOLD : ACCENT_CYAN;
                Bitmap own = art == null ? null : art.get("MapIconPlayer_01"), cone = art == null ? null : art.get("MapFovy_00");
                if (own != null) {   // the game's own arrow, with the wedge of what the camera sees
                    float r0 = dpf(14) * invS; fillPaint.setColor(dark ? 0x40E5BD57 : 0x33A8231A); c.drawCircle(lx, ly, dpf(15) * invS * pulse, fillPaint);
                    if (cone != null) { c.save(); c.translate(lx, ly); c.rotate((float) Math.toDegrees(useYaw)); float q = dpf(34) * invS / 114f; bmpPaint.setColorFilter(OotArt.tint(dark ? 0xFFFFE9B0 : 0xFFB0301C)); bmpPaint.setAlpha(200); c.drawBitmap(cone, null, new RectF(-128 * q, -215 * q, 128 * q, 41 * q), bmpPaint); bmpPaint.setColorFilter(null); bmpPaint.setAlpha(255); c.restore(); }
                    OotArt.put(c, own, lx, ly, r0, (float) Math.toDegrees(useYaw), bmpPaint);
                } else {

                fillPaint.setColor(chromeless ? 0x40E5BD57 : 0x3638D9F5);
                c.drawCircle(lx, ly, dp(13) * invS * pulse, fillPaint);

                c.save();
                c.translate(lx, ly);
                c.rotate((float) Math.toDegrees(useYaw));
                // Translucent 44-degree forward view-cone wedge showing live camera facing direction
                float coneR = dp(26) * invS;
                RectF coneOval = new RectF(-coneR, -coneR, coneR, coneR);
                fillPaint.setColor(chromeless ? 0x30E5BD57 : 0x2838D9F5);
                c.drawArc(coneOval, -112f, 44f, true, fillPaint);

                float sz = dp(9) * invS;
                Path arrow = new Path();
                arrow.moveTo(0f, -sz * 1.25f);
                arrow.lineTo(sz * 0.85f, sz * 0.9f);
                arrow.lineTo(0f, sz * 0.45f);
                arrow.lineTo(-sz * 0.85f, sz * 0.9f);
                arrow.close();
                ringPaint.setColor(BG_ROOT);
                ringPaint.setStrokeWidth(dp(3) * invS);
                c.drawPath(arrow, ringPaint);
                fillPaint.setColor(linkCol);
                c.drawPath(arrow, fillPaint);
                c.restore();
                }
                }
            } else offMapNote = false;

            c.restore();

            // Subtle antique-gold outer frame around the map instrument
            if (!chromeless) {
                ringPaint.setColor(STROKE_GOLD);
                ringPaint.setStrokeWidth(dp(1));
                c.drawRoundRect(frameRect, dp(10), dp(10), ringPaint);
            }
            c.restore();

            if (chromeless && offMapNote && bmp != null && !areaMapLoading) {
                String msg = "Link is off this map";
                textPaint.setTextAlign(Paint.Align.CENTER);
                textPaint.setColor(ACCENT_GOLD);
                float tw0 = textPaint.measureText(msg);
                badgeRect.set(w * 0.5f - tw0 * 0.5f - mp(12), mp(150), w * 0.5f + tw0 * 0.5f + mp(12), mp(150) + mp(28));
                c.drawRoundRect(badgeRect, mp(14), mp(14), pillPaint);
                c.drawText(msg, w * 0.5f, mp(150) + mp(14) + textPaint.getTextSize() * 0.35f, textPaint);
            }
            if (areaMapLoading ? android.os.SystemClock.uptimeMillis() - areaMapSince > 500 : bmp == null) {
                String msg = areaMapLoading ? "Loading in-game map\u2026"
                        : (areaMapError != null ? areaMapError : "Launch game to load map");
                textPaint.setTextAlign(Paint.Align.CENTER);
                textPaint.setColor(areaMapLoading ? ACCENT_CYAN : ACCENT_GOLD);
                float twMsg = textPaint.measureText(msg);
                badgeRect.set(w * 0.5f - twMsg * 0.5f - dp(10), h * 0.5f - dp(12),
                              w * 0.5f + twMsg * 0.5f + dp(10), h * 0.5f + dp(12));
                c.drawRoundRect(badgeRect, dp(8), dp(8), pillPaint);
                c.drawText(msg, w * 0.5f, h * 0.5f + dp(4), textPaint);
            }

            // Top-left area & era pill (tap to snap straight back to Live Area when previewing elsewhere)
            topBadgeTouchRect.setEmpty();
            CompanionData.Region r = CompanionData.regionById(rid);
            if (!chromeless) {
            boolean awayFromLive = liveRegionId != null && (!followLiveArea || !liveRegionId.equals(rid));
            String posTag = (livePosOk && rid != null && rid.equals(liveRegionId))
                    ? String.format(java.util.Locale.US, "  \u2022  %.0f, %.0f", liveX, liveZ)
                    : (awayFromLive ? "  \u2022  \u21A9 Tap for Live" : "");
            String badge = (awayFromLive ? "\u25CB " : "\u25CF ") + (r != null ? r.name : "Hyrule")
                    + (adultTimeline ? " (Adult)" : " (Child)") + posTag;
            textPaint.setTextAlign(Paint.Align.LEFT);
            textPaint.setColor(awayFromLive ? ACCENT_GOLD : ACCENT_CYAN);
            float tw = textPaint.measureText(badge);
            badgeRect.set(dp(6), dp(6), Math.min(w - dp(42), dp(18) + tw), dp(24));
            topBadgeTouchRect.set(badgeRect.left - dp(4), badgeRect.top - dp(4),
                    badgeRect.right + dp(6), badgeRect.bottom + dp(6));
            c.drawRoundRect(badgeRect, dp(8), dp(8), pillPaint);
            c.drawText(badge, dp(12), dp(19), textPaint);

            // Top-right miniature compass rose showing live heading
            float cr = dp(15), ccx = w - dp(22), ccy = dp(22);
            c.drawCircle(ccx, ccy, cr, pillPaint);
            ringPaint.setColor(STROKE_GOLD);
            ringPaint.setStrokeWidth(dp(1));
            c.drawCircle(ccx, ccy, cr, ringPaint);
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setColor(ACCENT_GOLD);
            c.drawText("N", ccx, ccy - cr + dp(10), textPaint);
            if (liveUvOk || livePosOk) {
                float cYaw = liveUvOk ? (drawUvInit ? drawUvYaw : liveUvYaw) : (drawPosInit ? drawYaw : liveYaw);
                c.save();
                c.translate(ccx, ccy + dp(2));
                c.rotate((float) Math.toDegrees(cYaw));
                ringPaint.setColor(ACCENT_CYAN);
                ringPaint.setStrokeWidth(dp(2));
                c.drawLine(0f, dp(4), 0f, -dp(7), ringPaint);
                c.restore();
            }
            }

            // Bottom compact RomFS pin filter pills (SK / ♥ / ★ / Chest / ✓ Hide / Dungeon Floor) + rich 2-line callout
            pillSkRect.setEmpty(); pillHpRect.setEmpty(); pillUpRect.setEmpty(); pillChestRect.setEmpty();
            pillHideDoneRect.setEmpty(); pillFloorRect.setEmpty();
            pinCalloutRect.setEmpty(); pinCalloutCloseRect.setEmpty();
            if (pinsMatch && (guide.pinsOpen(rid) || selectedRomfsPin != null)) {
                int skRem = 0, skTot = 0, hpRem = 0, hpTot = 0, upTot = 0, chRem = 0, chTot = 0, anyDone = 0;
                for (int i = 0; i < romfsPins.size(); i++) {
                    RomfsPin rp = romfsPins.get(i);
                    if (rp.done == 1) anyDone++;
                    if (rp.kind == 'S') { skTot++; if (rp.done != 1) skRem++; }
                    else if (rp.kind == 'H') { hpTot++; if (rp.done != 1) hpRem++; }
                    else if (rp.kind == 'F' || rp.kind == 'U') { upTot++; }
                    else if (rp.kind == 'T') { chTot++; if (rp.done != 1) chRem++; }
                }
                boolean bar = guide.pinsOpen(rid);   // (closed: only a found pin's own card, no counts)
                if (!bar) skTot = hpTot = upTot = chTot = anyDone = 0;
                float ph = dp(art != null ? 24 : 19), px = dp(6), py = h - dp(6) - ph - bottomInset;
                textPaint.setTextAlign(Paint.Align.LEFT);
                if (skTot > 0) px = countPill(c, pillSkRect, px, py, ph, "MapIconCollectSkullSign_00", "SK ", skRem + "/" + skTot, pinShowSk, ACCENT_GOLD);
                if (hpTot > 0) px = countPill(c, pillHpRect, px, py, ph, "MapIconCollectHeartPiece_00", "\u2665 ", hpRem + "/" + hpTot, pinShowHp, ACCENT_HEART);
                if (upTot > 0) px = countPill(c, pillUpRect, px, py, ph, "MapIconGreatFairy_00", "\u2605 ", String.valueOf(upTot), pinShowUp, 0xFF34D399);
                if (chTot > 0) px = countPill(c, pillChestRect, px, py, ph, "MapIconTreasure_00", "\u25A0 ", chRem + "/" + chTot, pinShowChest, 0xFFD4A259);
                if (anyDone > 0 && px + dp(60) < w - dp(6)) px = countPill(c, pillHideDoneRect, px, py, ph, "", "\u2713 ", pinHideCollected ? "Hid" : String.valueOf(anyDone), true, pinHideCollected ? ACCENT_CYAN : ACCENT_DONE);
                // Bottom-right dungeon floor selector pill (All / B2 / B1 / 1F / 2F...)
                if (bar && mapFloorCount > 1) {
                    int liveFl = (livePosOk && rid != null && rid.equals(liveRegionId)) ? estimateLiveFloor() : -1;
                    String flText;
                    if (selectedFloorFilter < 0) {
                        flText = (liveFl >= 0) ? ("Fl: All (" + floorLabel(liveFl) + ") \u25BE") : "Fl: All \u25BE";
                    } else {
                        flText = "Fl: " + floorLabel(selectedFloorFilter)
                                + (selectedFloorFilter == liveFl ? " \u25CF" : "") + " \u25BE";
                    }
                    if (art != null) flText = selectedFloorFilter < 0 ? floorLabel(shownFloor(rid)) + " \u25BE" : floorLabel(selectedFloorFilter) + (selectedFloorFilter == liveFl ? " \u25CF" : "") + " \u25BE";
                    float fw = textPaint.measureText(flText) + dp(art != null ? 26 : 12);
                    float fx = w - dp(6) - fw;
                    float fy = (fx > px + dp(4)) ? py : (py - ph - dp(4));
                    pillFloorRect.set(fx, fy, fx + fw, fy + ph); pillGround(c, pillFloorRect, selectedFloorFilter >= 0 ? ACCENT_CYAN : STROKE_GOLD);
                    textPaint.setColor(selectedFloorFilter >= 0 ? ACCENT_CYAN : ACCENT_GOLD);
                    c.drawText(flText, fx + dp(art != null ? 13 : 6), fy + ph / 2 + textPaint.getTextSize() * 0.36f, textPaint);
                }
                if (selectedRomfsPin != null) {
                    String flTag = selectedRomfsPin.floor >= 0 ? (" \u2022 " + floorLabel(selectedRomfsPin.floor)) : "";
                    String stTag = selectedRomfsPin.done == 1 ? " \u2022 \u2713 Collected"
                            : (selectedRomfsPin.done == 0 ? " \u2022 Remaining" : "");
                    String line1 = romfsPinLabel(selectedRomfsPin, rid) + flTag + stTag;
                    String line2 = romfsPinDistanceLine(selectedRomfsPin, rid);
                    boolean twoLine = !line2.isEmpty();
                    float w1 = textPaint.measureText(line1);
                    float w2 = twoLine ? subTextPaint.measureText(line2) : 0f;
                    float boxW = Math.min(w - dp(12), Math.max(w1, w2) + dp(34));
                    float boxH = twoLine ? dp(34) : dp(20);
                    float cy = py - boxH - dp(5);
                    pinCalloutRect.set(dp(6), cy, dp(6) + boxW, cy + boxH);
                    pinCalloutCloseRect.set(pinCalloutRect.right - dp(24), cy, pinCalloutRect.right, cy + boxH);
                    fillPaint.setColor(0xF2241810);
                    c.drawRoundRect(pinCalloutRect, dp(8), dp(8), fillPaint);
                    int rimCol = selectedRomfsPin.done == 1 ? ACCENT_DONE : pinAccentColor(selectedRomfsPin);
                    ringPaint.setColor(rimCol);
                    ringPaint.setStrokeWidth(dp(1));
                    c.drawRoundRect(pinCalloutRect, dp(8), dp(8), ringPaint);
                    textPaint.setTextAlign(Paint.Align.LEFT);
                    textPaint.setColor(selectedRomfsPin.done == 1 ? ACCENT_DONE : TEXT_MAIN);
                    c.drawText(line1, dp(13), cy + dp(13), textPaint);
                    if (twoLine) {
                        subTextPaint.setColor(ACCENT_CYAN);
                        c.drawText(line2, dp(13), cy + dp(27), subTextPaint);
                    }
                    textPaint.setTextAlign(Paint.Align.CENTER);
                    textPaint.setColor(TEXT_MUTED);
                    c.drawText("\u2715", pinCalloutRect.right - dp(12), cy + (twoLine ? dp(20) : dp(13)), textPaint);
                }
            }
        }

        private final java.util.HashMap<Integer, android.graphics.drawable.Drawable> pills = new java.util.HashMap<>();
        private void pillGround(Canvas c, RectF o, int line) {
            if (art != null) { android.graphics.drawable.Drawable g = pills.get(line); if (g == null) pills.put(line, g = plate(0xF0241810, line | 0xFF000000, 999)); g.setBounds((int) o.left, (int) o.top, (int) o.right, (int) o.bottom); g.draw(c); return; }
            c.drawRoundRect(o, dp(8), dp(8), pillPaint); ringPaint.setColor(line); ringPaint.setStrokeWidth(dp(1)); c.drawRoundRect(o, dp(8), dp(8), ringPaint);
        }
        /** One of the counts at the map's foot, tapped to show or hide its kind: where the next one starts */
        private float countPill(Canvas c, RectF o, float x, float y, float h, String name, String sign, String n, boolean on, int color) {
            Bitmap b = art == null ? null : art.get(name); String s = b != null ? n : sign + n; float side = dp(art != null ? 12 : 6), i = b != null ? h * 0.92f : 0, w = textPaint.measureText(s) + 2 * side + i; o.set(x, y, x + w, y + h); pillGround(c, o, on ? color : STROKE_DIM);
            if (b != null) { bmpPaint.setAlpha(on ? 255 : 90); OotArt.put(c, b, x + side + i * 0.42f, y + h / 2, h * 0.38f, 0, bmpPaint); bmpPaint.setAlpha(255); }
            textPaint.setColor(!on ? 0xFF9A8158 : b != null ? 0xFFF9EED6 : color); c.drawText(s, x + side + i, y + h / 2 + textPaint.getTextSize() * 0.36f, textPaint); return x + w + dp(4);
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            scaleDetector.onTouchEvent(e);
            int action = e.getActionMasked();
            if (action == MotionEvent.ACTION_DOWN) {
                downX = lastX = e.getX();
                downY = lastY = e.getY();
                dragging = false;
                return true;
            }
            if (action == MotionEvent.ACTION_MOVE && !scaleDetector.isInProgress() && scale > 1.01f) {
                float dx = e.getX() - lastX, dy = e.getY() - lastY;
                if (Math.hypot(e.getX() - downX, e.getY() - downY) > dp(6)) dragging = true;
                if (dragging) {
                    panX += dx; panY += dy;
                    clampPan();
                    invalidate();
                }
                lastX = e.getX(); lastY = e.getY();
                return true;
            }
            if (action == MotionEvent.ACTION_UP && !dragging && !scaleDetector.isInProgress()) {
                float tx = e.getX(), ty = e.getY();
                // Single tap on top-left area pill snaps back to Live Area immediately
                if (!topBadgeTouchRect.isEmpty() && topBadgeTouchRect.contains(tx, ty) && liveRegionId != null) {
                    returnToLiveNav();
                    return true;
                }
                // Filter & floor pill taps
                if (!pillSkRect.isEmpty() && pillSkRect.contains(tx, ty)) { pinShowSk = !pinShowSk; invalidate(); mapView.invalidate(); return true; }
                if (!pillHpRect.isEmpty() && pillHpRect.contains(tx, ty)) { pinShowHp = !pinShowHp; invalidate(); mapView.invalidate(); return true; }
                if (!pillUpRect.isEmpty() && pillUpRect.contains(tx, ty)) { pinShowUp = !pinShowUp; invalidate(); mapView.invalidate(); return true; }
                if (!pillChestRect.isEmpty() && pillChestRect.contains(tx, ty)) { pinShowChest = !pinShowChest; invalidate(); mapView.invalidate(); return true; }
                if (!pillHideDoneRect.isEmpty() && pillHideDoneRect.contains(tx, ty)) { pinHideCollected = !pinHideCollected; invalidate(); mapView.invalidate(); return true; }
                if (!pillFloorRect.isEmpty() && pillFloorRect.contains(tx, ty)) { cycleDungeonFloor(); invalidate(); mapView.invalidate(); return true; }
                if (!pinCalloutRect.isEmpty() && pinCalloutRect.contains(tx, ty)) {
                    if (pinCalloutCloseRect.contains(tx, ty)) {
                        selectedRomfsPin = null;
                    } else if (selectedRomfsPin != null) {
                        if (chromeless) openPinNotes(selectedRomfsPin); else syncSidebarToRomfsPin(selectedRomfsPin);
                    }
                    invalidate();
                    return true;
                }

                // Hit-test visible decluttered RomFS pins
                if (!romfsPins.isEmpty() && dstRect.width() > 10f) {
                    float mx = (tx - panX) / scale;
                    float my = (ty - panY) / scale;
                    float bestD = dp(18) / (float) Math.sqrt(scale);
                    RomfsPin hit = null;
                    int n = computePinLayout(dstRect, scale, activeLiveRegionId());
                    for (int i = 0; i < n; i++) {
                        float d = (float) Math.hypot(mx - layDrawX[i], my - layDrawY[i]);
                        if (d < bestD) { bestD = d; hit = layPins[i]; }
                    }
                    if (hit != null) {
                        selectedRomfsPin = (hit == selectedRomfsPin) ? null : hit;
                        invalidate();
                        return true;
                    }
                }
                long now = System.currentTimeMillis();
                if (now - lastTapMs < 280L) {
                    if (scale > 1.05f) { scale = 1.0f; panX = 0f; panY = 0f; }
                    else {
                        scale = 2.0f;
                        panX = e.getX() - e.getX() * scale;
                        panY = e.getY() - e.getY() * scale;
                        clampPan();
                    }
                    lastTapMs = 0L;
                    invalidate();
                    return true;
                }
                lastTapMs = now;
            }
            return true;
        }
    }
}
