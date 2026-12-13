// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import java.io.File;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Host-side driver selection regression, using empty files as packaged driver markers. */
public final class GpuDriverTest {
    private static final String STAMP = "current package and system";

    private static void expect(Object actual, Object wanted) {
        if (!actual.equals(wanted)) throw new AssertionError("expected " + wanted + ", got " + actual);
    }

    private static void expectOrder(File libs, List<String> record, boolean preferTurnip,
                                    GpuDriver... wanted) {
        expect(GpuDriver.order(libs, record, STAMP, preferTurnip), Arrays.asList(wanted));
    }

    public static void main(String[] args) throws Exception {
        File libs = Files.createTempDirectory("idroid-drivers").toFile();
        File shim = new File(libs, "libidroid_vulkan.so");
        File turnip = new File(libs, "libvulkan_freedreno.so");
        File panvk = new File(libs, "libvulkan_panfrost.so");
        List<String> empty = Collections.emptyList();
        List<String> rememberedPanvk = Arrays.asList("panvk", STAMP);
        try {
            expect(GpuDriver.SYSTEM.needsCpuCompositor(), false);
            expect(GpuDriver.TURNIP.needsCpuCompositor(), false);
            expect(GpuDriver.PANVK.needsCpuCompositor(), false);
            expectOrder(libs, empty, false, GpuDriver.SYSTEM);
            Files.createFile(panvk.toPath());
            expectOrder(libs, rememberedPanvk, false, GpuDriver.SYSTEM);
            Files.createFile(shim.toPath());
            expectOrder(libs, empty, false, GpuDriver.SYSTEM, GpuDriver.PANVK);
            Files.createFile(turnip.toPath());
            expectOrder(libs, empty, false, GpuDriver.SYSTEM, GpuDriver.TURNIP, GpuDriver.PANVK);
            expectOrder(libs, rememberedPanvk, false, GpuDriver.PANVK, GpuDriver.SYSTEM, GpuDriver.TURNIP);
            expectOrder(libs, Arrays.asList("turnip", STAMP), false,
                    GpuDriver.TURNIP, GpuDriver.SYSTEM, GpuDriver.PANVK);
            expectOrder(libs, Arrays.asList("system", STAMP), true,
                    GpuDriver.TURNIP, GpuDriver.SYSTEM, GpuDriver.PANVK);
            expectOrder(libs, Arrays.asList("panvk", "old"), false,
                    GpuDriver.SYSTEM, GpuDriver.TURNIP, GpuDriver.PANVK);
            Files.delete(panvk.toPath());
            expectOrder(libs, rememberedPanvk, false, GpuDriver.SYSTEM, GpuDriver.TURNIP);
            expect(GpuDriver.SYSTEM.options(libs.getPath()), empty);
            expect(GpuDriver.TURNIP.options(libs.getPath(), "TU_DEBUG=", "FD_DEV_FEATURES=enable_tp_ubwc_flag_hint=1"),
                    Arrays.asList("--env", "TU_DEBUG=", "--env", "FD_DEV_FEATURES=enable_tp_ubwc_flag_hint=1",
                            "--driver", libs.getPath()));
            expect(GpuDriver.PANVK.options(libs.getPath()), Arrays.asList(
                    "--env", "IDROID_VULKAN_DRIVER_NAME=libvulkan_panfrost.so",
                    "--env", "IDROID_VULKAN_REQUIRE_DRIVER=1",
                    "--env", "MESA_GRALLOC_LINEAR=1",
                    "--driver", libs.getPath()));
            System.out.println("GpuDriverTest: passed");
        } finally {
            Files.deleteIfExists(panvk.toPath());
            Files.deleteIfExists(turnip.toPath());
            Files.deleteIfExists(shim.toPath());
            Files.delete(libs.toPath());
        }
    }
}
