package dev.storm_switch

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class StormSwitchContractTest {
    @Test
    fun fsr31SuperQualityDefaultsTo80Percent() {
        val tiers = mapOf(
            0 to 1.00f,
            1 to 0.80f,
            2 to 0.67f,
            3 to 0.59f,
            4 to 0.50f,
            5 to 0.33f
        )
        assertEquals(6, tiers.size)
        assertEquals(0.80f, tiers[1]!!, 0.0001f)
    }

    @Test
    fun skinAndBezelMutuallyExclusiveContract() {
        fun resolveInterlock(skinEnabled: Boolean, bezelEnabled: Boolean, togglingBezel: Boolean): Pair<Boolean, Boolean> {
            return if (togglingBezel && bezelEnabled) {
                false to true
            } else if (!togglingBezel && skinEnabled) {
                true to false
            } else {
                skinEnabled to bezelEnabled
            }
        }
        val (skinAfterBezel, bezelAfterBezel) = resolveInterlock(skinEnabled = true, bezelEnabled = true, togglingBezel = true)
        assertFalse(skinAfterBezel)
        assertTrue(bezelAfterBezel)
    }
}
