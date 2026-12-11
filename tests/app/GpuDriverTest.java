// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import java.io.File;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Host-side regression for driver selection; does not require the Android SDK or a GPU. */
public final class GpuDriverTest {
    private static void expect(Object actual, Object wanted) {
        if (!actual.equals(wanted)) throw new AssertionError("expected " + wanted + ", got " + actual);
    }

    public static void main(String[] args) throws Exception {
        File libs = Files.createTempDirectory("idroid-drivers").toFile();
        File shim = new File(libs, "libidroid_vulkan.so");
        File turnip = new File(libs, "libvulkan_freedreno.so");
        File panvk = new File(libs, "libvulkan_panfrost.so");
        List<String> empty = Collections.emptyList();
        String stamp = "current";
        try {
            expect(GpuDriver.order(libs, empty, stamp), Arrays.asList(GpuDriver.SYSTEM));
            Files.createFile(panvk.toPath());
            expect(GpuDriver.order(libs, empty, stamp), Arrays.asList(GpuDriver.SYSTEM));
            Files.createFile(shim.toPath());
            expect(GpuDriver.order(libs, empty, stamp), Arrays.asList(GpuDriver.SYSTEM, GpuDriver.PANVK));
            Files.createFile(turnip.toPath());
            expect(GpuDriver.order(libs, empty, stamp),
                    Arrays.asList(GpuDriver.SYSTEM, GpuDriver.TURNIP, GpuDriver.PANVK));
            expect(GpuDriver.order(libs, Arrays.asList("panvk", stamp), stamp),
                    Arrays.asList(GpuDriver.PANVK, GpuDriver.SYSTEM, GpuDriver.TURNIP));
            expect(GpuDriver.order(libs, Arrays.asList("turnip", stamp), stamp),
                    Arrays.asList(GpuDriver.TURNIP, GpuDriver.SYSTEM, GpuDriver.PANVK));
            expect(GpuDriver.order(libs, Arrays.asList("panvk", "old"), stamp),
                    Arrays.asList(GpuDriver.SYSTEM, GpuDriver.TURNIP, GpuDriver.PANVK));
            Files.delete(panvk.toPath());
            expect(GpuDriver.order(libs, Arrays.asList("panvk", stamp), stamp),
                    Arrays.asList(GpuDriver.SYSTEM, GpuDriver.TURNIP));
            expect(GpuDriver.SYSTEM.options(libs), empty);
            expect(GpuDriver.TURNIP.options(libs),
                    Arrays.asList("--env", "TU_DEBUG=noubwc", "--driver", libs.getPath()));
            expect(GpuDriver.PANVK.options(libs), Arrays.asList(
                    "--env", "IDROID_VULKAN_DRIVER_NAME=libvulkan_panfrost.so",
                    "--env", "IDROID_VULKAN_REQUIRE_DRIVER=1", "--driver", libs.getPath()));
            System.out.println("GpuDriverTest: passed");
        } finally {
            Files.deleteIfExists(panvk.toPath());
            Files.deleteIfExists(turnip.toPath());
            Files.deleteIfExists(shim.toPath());
            Files.delete(libs.toPath());
        }
    }
}
