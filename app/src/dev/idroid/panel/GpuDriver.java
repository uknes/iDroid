// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** The system Vulkan driver and the alternatives that an APK can carry. */
enum GpuDriver {
    SYSTEM("system", "the device's driver", null),
    TURNIP("turnip", "Turnip", "libvulkan_freedreno.so"),
    PANVK("panvk", "PanVK", "libvulkan_panfrost.so");

    private static final String SHIM = "libidroid_vulkan.so";
    final String id;
    final String label;
    final String library;

    GpuDriver(String id, String label, String library) {
        this.id = id;
        this.label = label;
        this.library = library;
    }

    boolean packagedIn(File libs) {
        return this == SYSTEM || (new File(libs, SHIM).exists() && new File(libs, library).exists());
    }

    boolean needsCpuCompositor() {
        return false;
    }

    /** Tries the last working driver first while the package and system are unchanged. */
    static List<GpuDriver> order(File libs, List<String> record, String stamp, boolean preferTurnip) {
        List<GpuDriver> order = new ArrayList<>();
        for (GpuDriver driver : values()) {
            if (!driver.packagedIn(libs)) continue;
            if (preferTurnip ? driver == TURNIP : record.equals(Arrays.asList(driver.id, stamp)))
                order.add(0, driver);
            else
                order.add(driver);
        }
        return order;
    }

    List<String> options(String libs, String... turnipEnv) {
        if (this == SYSTEM) return Collections.emptyList();
        List<String> options = new ArrayList<>();
        if (this == TURNIP) {
            for (String env : turnipEnv) Collections.addAll(options, "--env", env);
        } else {
            Collections.addAll(options,
                    "--env", "IDROID_VULKAN_DRIVER_NAME=" + library,
                    "--env", "IDROID_VULKAN_REQUIRE_DRIVER=1",
                    "--env", "MESA_GRALLOC_LINEAR=1");
        }
        Collections.addAll(options, "--driver", libs);
        return options;
    }
}
