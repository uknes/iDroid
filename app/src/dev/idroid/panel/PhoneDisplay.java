// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

/** The phone's logical size and the pixels drawn per point, fixed for one boot. */
final class PhoneDisplay {
    static final String PREFS = "phone-display", WIDTH = "points", SCALE = "scale",
            NATIVE_ASPECT = "native_aspect";
    static final int AUTO = -1;
    static final int[] WIDTHS = {320, 346, 390, 460, 520};
    private static final float MIN_ASPECT = 1.77f, MAX_ASPECT = 2.50f;
    final int points, quality, scale, width, height;
    final boolean nativeAspect;

    PhoneDisplay(int requested, int quality) {
        this(requested, quality, false, false, 0, 0);
    }

    PhoneDisplay(int requested, int quality, boolean saving) {
        this(requested, quality, saving, false, 0, 0);
    }

    PhoneDisplay(int requested, int quality, boolean saving,
                 boolean nativeAspect, int screenWidth, int screenHeight) {
        int valid = 390;
        for (int w : WIDTHS) if (w == requested) valid = w;
        points = valid;
        this.quality = quality == AUTO || quality == 2 ? quality : 3;
        scale = this.quality == AUTO ? (saving ? 2 : 3) : this.quality;
        width = points * scale;
        this.nativeAspect = nativeAspect;
        // Round in points first so both backing scales have the same layout and even pixels.
        if (nativeAspect && screenWidth > 0 && screenHeight > 0) {
            float lo = Math.min(screenWidth, screenHeight);
            float hi = Math.max(screenWidth, screenHeight);
            float aspect = Math.max(MIN_ASPECT, Math.min(MAX_ASPECT, hi / lo));
            height = 2 * Math.round(points * aspect / 2f) * scale;
        } else {
            height = 2 * Math.round(points * 422f / 390f) * scale;
        }
    }

    private PhoneDisplay(int points, int scale, int height, boolean nativeAspect) {
        this.points = points;
        this.quality = scale;
        this.scale = scale;
        this.width = points * scale;
        this.height = height;
        this.nativeAspect = nativeAspect;
    }

    static int[] screenSize(android.content.Context c) {
        android.view.WindowManager wm = c.getSystemService(android.view.WindowManager.class);
        if (wm != null) {
            if (android.os.Build.VERSION.SDK_INT >= 30) {
                android.graphics.Rect b = wm.getMaximumWindowMetrics().getBounds();
                return new int[]{b.width(), b.height()};
            }
            android.util.DisplayMetrics dm = new android.util.DisplayMetrics();
            wm.getDefaultDisplay().getRealMetrics(dm);
            return new int[]{dm.widthPixels, dm.heightPixels};
        }
        android.util.DisplayMetrics dm = c.getResources().getDisplayMetrics();
        return new int[]{dm.widthPixels, dm.heightPixels};
    }

    String spec() { return mode() + "@" + scale; }

    PhoneDisplay effective(java.util.List<String> args) {
        int i = args.lastIndexOf("--phone-display");
        if (i < 0 && quality == AUTO && !nativeAspect && args.contains("--panel")) return null;
        if (i < 0) return standard() ? null : this;
        if (i + 1 < args.size()) {
            PhoneDisplay parsed = parse(args.get(i + 1));
            if (parsed != null) return parsed;
        }
        throw new IllegalArgumentException("Invalid --phone-display");
    }

    private static PhoneDisplay parse(String spec) {
        int x = spec.indexOf('x'), at = spec.indexOf('@');
        if (x <= 0 || at <= x + 1 || at + 1 >= spec.length()) return null;
        try {
            int w = Integer.parseInt(spec.substring(0, x));
            int h = Integer.parseInt(spec.substring(x + 1, at));
            int s = Integer.parseInt(spec.substring(at + 1));
            if (s != 2 && s != 3) return null;
            for (int pts : WIDTHS) {
                if (w != pts * s) continue;
                int stdH = 2 * Math.round(pts * 422f / 390f) * s;
                if (h == stdH) return new PhoneDisplay(pts, s, h, false);
                float aspect = h / (float) w;
                if (h % (2 * s) == 0 && aspect >= 1.70f && aspect <= 2.55f)
                    return new PhoneDisplay(pts, s, h, true);
            }
        } catch (NumberFormatException ignored) { }
        return null;
    }

    boolean standard() { return points == 390 && scale == 3 && !nativeAspect; }
    String mode() { return width + "x" + height; }
}
