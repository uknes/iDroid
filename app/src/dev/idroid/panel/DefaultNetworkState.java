// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

/** Default-network callback ordering; callers serialize all events. */
final class DefaultNetworkState<N> {
    private N active;

    /** A new default invalidates the previous network's published properties. */
    boolean available(N network) {
        if (network.equals(active)) return false;
        active = network;
        return true;
    }

    boolean accepts(N network) {
        return network.equals(active);
    }

    boolean lost(N network) {
        if (!accepts(network)) return false;
        active = null;
        return true;
    }
}
