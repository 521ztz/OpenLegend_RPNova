package com.openlegend.rpnova

private var failures = 0

private fun assertEquals(label: String, expected: Any?, actual: Any?) {
    if (expected != actual) {
        System.err.println("FAIL [$label]: expected=$expected actual=$actual")
        failures += 1
    }
}

private fun assertTrue(label: String, condition: Boolean) {
    if (!condition) {
        System.err.println("FAIL [$label]: expected true")
        failures += 1
    }
}

private fun assertFalse(label: String, condition: Boolean) {
    if (condition) {
        System.err.println("FAIL [$label]: expected false")
        failures += 1
    }
}

fun main() {
    // 1. Repro (API 30+): after entering name and SDL COMMAND_TEXTEDIT_HIDE,
    // mTextEdit stays View.VISIBLE with 0x0 size and IME is hidden.
    val postHideApi30 = SoftKeyboardSnapshot(
        imeInsetsVisible = false,
        textEditVisible = true,
        textEditWidth = 0,
        textEditHeight = 0,
        textEditHasFocus = false,
        immAcceptingText = false,
        rootHeightPx = 960,
        visibleFrameBottomPx = 960,
    )
    val postHideApi30Visible = SystemBackImePolicy.isSoftKeyboardVisible(postHideApi30)
    assertFalse("api30_post_hide_keyboard_hidden", postHideApi30Visible)
    assertEquals(
        "api30_post_hide_back_dispatches_to_game",
        BackDispatchResult(BackKeyAction.DISPATCH_TO_GAME, false),
        SystemBackImePolicy.decideBackKey(
            actionDown = true,
            actionUp = false,
            repeatCount = 0,
            softKeyboardVisible = postHideApi30Visible,
            forwardingToIme = false,
        ),
    )

    // 2. Repro (API < 30 fallback, imeInsetsVisible == null): same post-COMMAND_TEXTEDIT_HIDE state.
    val postHideFallback = postHideApi30.copy(imeInsetsVisible = null)
    val postHideFallbackVisible = SystemBackImePolicy.isSoftKeyboardVisible(postHideFallback)
    assertFalse("fallback_post_hide_keyboard_hidden", postHideFallbackVisible)
    assertEquals(
        "fallback_post_hide_back_dispatches_to_game",
        BackDispatchResult(BackKeyAction.DISPATCH_TO_GAME, false),
        SystemBackImePolicy.decideBackKey(
            actionDown = true,
            actionUp = false,
            repeatCount = 0,
            softKeyboardVisible = postHideFallbackVisible,
            forwardingToIme = false,
        ),
    )

    // 3. Active IME (API 30+): forward ACTION_DOWN, repeat even after IME hides, and matching ACTION_UP.
    val activeApi30 = SoftKeyboardSnapshot(
        imeInsetsVisible = true,
        textEditVisible = true,
        textEditWidth = 200,
        textEditHeight = 45,
        textEditHasFocus = true,
        immAcceptingText = true,
        rootHeightPx = 960,
        visibleFrameBottomPx = 560,
    )
    assertTrue("api30_active_ime_visible", SystemBackImePolicy.isSoftKeyboardVisible(activeApi30))
    val firstDown = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 0,
        softKeyboardVisible = true,
        forwardingToIme = false,
    )
    assertEquals(
        "api30_active_ime_down_forwards",
        BackDispatchResult(BackKeyAction.FORWARD_TO_IME, true),
        firstDown,
    )
    val repeatAfterHide = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 1,
        softKeyboardVisible = false,
        forwardingToIme = firstDown.nextForwardingToIme,
    )
    assertEquals(
        "api30_active_ime_repeat_keeps_forwarding",
        BackDispatchResult(BackKeyAction.FORWARD_TO_IME, true),
        repeatAfterHide,
    )
    val upAfterHide = SystemBackImePolicy.decideBackKey(
        actionDown = false,
        actionUp = true,
        repeatCount = 0,
        softKeyboardVisible = false,
        forwardingToIme = repeatAfterHide.nextForwardingToIme,
    )
    assertEquals(
        "api30_active_ime_up_forwards_and_clears",
        BackDispatchResult(BackKeyAction.FORWARD_TO_IME, false),
        upAfterHide,
    )
    val nextFreshDown = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 0,
        softKeyboardVisible = false,
        forwardingToIme = upAfterHide.nextForwardingToIme,
    )
    assertEquals(
        "api30_fresh_down_after_hide_dispatches_to_game",
        BackDispatchResult(BackKeyAction.DISPATCH_TO_GAME, false),
        nextFreshDown,
    )

    // 4. API < 30 fallback cases.
    val dockedFallback = SoftKeyboardSnapshot(
        imeInsetsVisible = null,
        textEditVisible = false,
        textEditWidth = 0,
        textEditHeight = 0,
        textEditHasFocus = false,
        immAcceptingText = false,
        rootHeightPx = 960,
        visibleFrameBottomPx = 560,
    )
    assertTrue("fallback_docked_occluding_ime", SystemBackImePolicy.isSoftKeyboardVisible(dockedFallback))

    val floatingFallback = SoftKeyboardSnapshot(
        imeInsetsVisible = null,
        textEditVisible = true,
        textEditWidth = 200,
        textEditHeight = 45,
        textEditHasFocus = true,
        immAcceptingText = true,
        rootHeightPx = 960,
        visibleFrameBottomPx = 960,
    )
    assertTrue("fallback_floating_ime_visible", SystemBackImePolicy.isSoftKeyboardVisible(floatingFallback))

    val zeroSizeWithAcceptingText = SoftKeyboardSnapshot(
        imeInsetsVisible = null,
        textEditVisible = true,
        textEditWidth = 0,
        textEditHeight = 0,
        textEditHasFocus = true,
        immAcceptingText = true,
        rootHeightPx = 960,
        visibleFrameBottomPx = 960,
    )
    assertFalse("fallback_zero_size_even_if_accepting_text", SystemBackImePolicy.isSoftKeyboardVisible(zeroSizeWithAcceptingText))

    val unfocusedNonZeroFallback = floatingFallback.copy(textEditHasFocus = false)
    assertFalse("fallback_unfocused_hidden", SystemBackImePolicy.isSoftKeyboardVisible(unfocusedNonZeroFallback))

    // 5. Long-press when IME is hidden: repeat and up are consumed as no-ops.
    val gameDown = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 0,
        softKeyboardVisible = false,
        forwardingToIme = false,
    )
    assertEquals("hidden_down", BackDispatchResult(BackKeyAction.DISPATCH_TO_GAME, false), gameDown)
    val gameRepeat = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 1,
        softKeyboardVisible = false,
        forwardingToIme = gameDown.nextForwardingToIme,
    )
    assertEquals("hidden_repeat", BackDispatchResult(BackKeyAction.CONSUME_NOOP, false), gameRepeat)
    val gameUp = SystemBackImePolicy.decideBackKey(
        actionDown = false,
        actionUp = true,
        repeatCount = 0,
        softKeyboardVisible = false,
        forwardingToIme = gameRepeat.nextForwardingToIme,
    )
    assertEquals("hidden_up", BackDispatchResult(BackKeyAction.CONSUME_NOOP, false), gameUp)

    // 6. API 30+ authoritative false overrides even non-zero focus/visible frame heuristics.
    val api30AuthoritativeFalse = activeApi30.copy(imeInsetsVisible = false)
    assertFalse("api30_authoritative_false", SystemBackImePolicy.isSoftKeyboardVisible(api30AuthoritativeFalse))

    if (failures > 0) {
        System.err.println("SystemBackImePolicyTest FAILED ($failures failures)")
        kotlin.system.exitProcess(1)
    }
    println("SystemBackImePolicyTest PASSED")
}
