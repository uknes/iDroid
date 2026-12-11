// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Drivers packaged with gpu-host, in fallback order. No device is accepted until its probe passes. */
enum GpuDriver {
    SYSTEM("system", "the device's driver", null),
    TURNIP("turnip", "Turnip", "libvulkan_freedreno.so"),
    PANVK("panvk", "PanVK", "libvulkan_panfrost.so");

    final String id;
    final String label;
    private final String library;
    private static final String SHIM = "libidroid_vulkan.so";

    GpuDriver(String id, String label, String library) {
        this.id = id;
        this.label = label;
        this.library = library;
    }

    /** The remembered driver is tried first only while the package and system are unchanged. */
    static List<GpuDriver> order(File libs, List<String> record, String stamp) {
        List<GpuDriver> order = new ArrayList<>();
        order.add(SYSTEM);
        if (new File(libs, SHIM).isFile()) {
            for (GpuDriver driver : Arrays.asList(TURNIP, PANVK))
                if (new File(libs, driver.library).isFile()) order.add(driver);
        }
        for (GpuDriver driver : new ArrayList<>(order)) {
            if (record.equals(Arrays.asList(driver.id, stamp))) {
                order.remove(driver);
                order.add(0, driver);
                break;
            }
        }
        return order;
    }

    /** PanVK is opt-in at packaging time; never claim it worked after a stock-driver fallback. */
    List<String> options(File libs) {
        List<String> options = new ArrayList<>();
        if (this == SYSTEM) return options;
        if (this == TURNIP) Collections.addAll(options, "--env", "TU_DEBUG=noubwc");
        if (this == PANVK) Collections.addAll(options,
                "--env", "IDROID_VULKAN_DRIVER_NAME=" + library,
                "--env", "IDROID_VULKAN_REQUIRE_DRIVER=1");
        Collections.addAll(options, "--driver", libs.getPath());
        return options;
    }
}
