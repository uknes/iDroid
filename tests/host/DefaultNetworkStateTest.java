// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

public final class DefaultNetworkStateTest {
    private static void expect(boolean condition) {
        if (!condition) throw new AssertionError("default network event ordering");
    }

    public static void main(String[] args) {
        DefaultNetworkState<String> state = new DefaultNetworkState<>();
        expect(!state.accepts("wifi"));
        expect(!state.lost("wifi"));
        expect(state.available("wifi"));
        expect(state.accepts("wifi"));
        expect(!state.available(new String("wifi")));
        expect(state.available("cell"));
        expect(!state.accepts("wifi"));
        expect(!state.lost("wifi"));
        expect(state.accepts("cell"));
        expect(state.lost("cell"));
        expect(!state.accepts("cell"));
        expect(!state.lost("cell"));
        expect(state.available("wifi"));
        expect(state.accepts("wifi"));
        expect(!state.accepts("cell"));
        System.out.println("DefaultNetworkStateTest: passed");
    }
}
