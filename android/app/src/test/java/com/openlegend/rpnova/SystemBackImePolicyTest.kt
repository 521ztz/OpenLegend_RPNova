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
            dismissingIme = false,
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
            dismissingIme = false,
        ),
    )

    // 3. Active IME (API 30+): Back MUST directly DISMISS_IME (never forward ACTION_UP to SDLDummyEdit.onKeyPreIme),
    // consume repeats & matching ACTION_UP as no-ops, and only dispatch the NEXT fresh press to game.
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
        dismissingIme = false,
    )
    assertEquals(
        "api30_active_ime_down_dismisses",
        BackDispatchResult(BackKeyAction.DISMISS_IME, true),
        firstDown,
    )
    val repeatAfterHide = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 1,
        softKeyboardVisible = false,
        dismissingIme = firstDown.nextDismissingIme,
    )
    assertEquals(
        "api30_active_ime_repeat_consumed_noop",
        BackDispatchResult(BackKeyAction.CONSUME_NOOP, true),
        repeatAfterHide,
    )
    val upAfterHide = SystemBackImePolicy.decideBackKey(
        actionDown = false,
        actionUp = true,
        repeatCount = 0,
        softKeyboardVisible = false,
        dismissingIme = repeatAfterHide.nextDismissingIme,
    )
    assertEquals(
        "api30_active_ime_up_consumed_and_clears",
        BackDispatchResult(BackKeyAction.CONSUME_NOOP, false),
        upAfterHide,
    )
    val nextFreshDown = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 0,
        softKeyboardVisible = false,
        dismissingIme = upAfterHide.nextDismissingIme,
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
        dismissingIme = false,
    )
    assertEquals("hidden_down", BackDispatchResult(BackKeyAction.DISPATCH_TO_GAME, false), gameDown)
    val gameRepeat = SystemBackImePolicy.decideBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 1,
        softKeyboardVisible = false,
        dismissingIme = gameDown.nextDismissingIme,
    )
    assertEquals("hidden_repeat", BackDispatchResult(BackKeyAction.CONSUME_NOOP, false), gameRepeat)
    val gameUp = SystemBackImePolicy.decideBackKey(
        actionDown = false,
        actionUp = true,
        repeatCount = 0,
        softKeyboardVisible = false,
        dismissingIme = gameRepeat.nextDismissingIme,
    )
    assertEquals("hidden_up", BackDispatchResult(BackKeyAction.CONSUME_NOOP, false), gameUp)

    // 6. API 30+ authoritative false overrides even non-zero focus/visible frame heuristics.
    val api30AuthoritativeFalse = activeApi30.copy(imeInsetsVisible = false)
    assertFalse("api30_authoritative_false", SystemBackImePolicy.isSoftKeyboardVisible(api30AuthoritativeFalse))

    // 7. ImeVisibilityTracker: Back dismiss, system down-triangle dismiss, reopen, stale events, and pause reset.
    val tracker = ImeVisibilityTracker()
    assertEquals("tracker_initial_shown", ImeVisibilityEvent.SHOWN, tracker.onObservedVisibility(true))
    assertTrue("tracker_visible_after_shown", tracker.visible)
    assertEquals("tracker_dup_shown", ImeVisibilityEvent.NONE, tracker.onObservedVisibility(true))

    // 7a. Back dismiss emits HIDDEN once, suppresses intermediate true and trailing false.
    assertEquals("tracker_back_dismiss", ImeVisibilityEvent.HIDDEN, tracker.onDismissRequestedByBack())
    assertFalse("tracker_hidden_after_back", tracker.visible)
    assertEquals("tracker_suppress_mid_true", ImeVisibilityEvent.NONE, tracker.onObservedVisibility(true))
    assertEquals("tracker_trailing_false_clears_suppress", ImeVisibilityEvent.NONE, tracker.onObservedVisibility(false))

    // 7b. Reopen after Back dismiss emits SHOWN on next true.
    tracker.onReopenRequestedByNative()
    assertEquals("tracker_reopen_after_back_shown", ImeVisibilityEvent.SHOWN, tracker.onObservedVisibility(true))
    assertTrue("tracker_visible_after_reopen", tracker.visible)

    // 7c. System down-triangle dismiss emits HIDDEN, reopen emits SHOWN; repeated cycles work.
    assertEquals("tracker_triangle_hidden", ImeVisibilityEvent.HIDDEN, tracker.onObservedVisibility(false))
    assertEquals("tracker_triangle_dup_hidden", ImeVisibilityEvent.NONE, tracker.onObservedVisibility(false))
    tracker.onReopenRequestedByNative()
    assertEquals("tracker_reopen_after_triangle_shown", ImeVisibilityEvent.SHOWN, tracker.onObservedVisibility(true))
    assertEquals("tracker_cycle2_hidden", ImeVisibilityEvent.HIDDEN, tracker.onObservedVisibility(false))
    tracker.onReopenRequestedByNative()
    assertEquals("tracker_cycle2_shown", ImeVisibilityEvent.SHOWN, tracker.onObservedVisibility(true))

    // 7d. Reopen requested during in-flight hide animation: stale false does not emit HIDDEN.
    assertEquals("tracker_back_dismiss_inflight", ImeVisibilityEvent.HIDDEN, tracker.onDismissRequestedByBack())
    tracker.onReopenRequestedByNative()
    assertEquals("tracker_stale_false_no_hidden", ImeVisibilityEvent.NONE, tracker.onObservedVisibility(false))
    assertEquals("tracker_inflight_reopen_shown", ImeVisibilityEvent.SHOWN, tracker.onObservedVisibility(true))

    // 7e. Pause resets tracker cleanly.
    tracker.onPause()
    assertFalse("tracker_hidden_after_pause", tracker.visible)
    assertEquals("tracker_shown_after_pause", ImeVisibilityEvent.SHOWN, tracker.onObservedVisibility(true))

    // 7f. Native-initiated dismiss emits NONE and suppresses trailing true/false.
    assertEquals("tracker_native_dismiss", ImeVisibilityEvent.NONE, tracker.onDismissRequestedByNative())
    assertFalse("tracker_hidden_after_native_dismiss", tracker.visible)
    assertEquals("tracker_native_suppress_true", ImeVisibilityEvent.NONE, tracker.onObservedVisibility(true))
    assertEquals("tracker_native_clear_suppress_false", ImeVisibilityEvent.NONE, tracker.onObservedVisibility(false))
    tracker.onReopenRequestedByNative()
    assertEquals("tracker_native_reopen_shown", ImeVisibilityEvent.SHOWN, tracker.onObservedVisibility(true))

    // 8. Android fallback BACK synthesis (e.g. from unhandled BUTTON_B) MUST be ignored as CONSUME_NOOP.
    assertEquals(
        "fallback_back_down_consumed_noop",
        BackDispatchResult(BackKeyAction.CONSUME_NOOP, false),
        SystemBackImePolicy.decideBackKey(
            actionDown = true,
            actionUp = false,
            repeatCount = 0,
            softKeyboardVisible = false,
            dismissingIme = false,
            isFallback = true,
        ),
    )
    assertEquals(
        "fallback_back_up_preserves_dismissing_state",
        BackDispatchResult(BackKeyAction.CONSUME_NOOP, true),
        SystemBackImePolicy.decideBackKey(
            actionDown = false,
            actionUp = true,
            repeatCount = 0,
            softKeyboardVisible = true,
            dismissingIme = true,
            isFallback = true,
        ),
    )

    // 9. IME composing span helper.
    assertFalse("composing_none", SystemBackImePolicy.isComposingSpanActive(-1, -1))
    assertFalse("composing_start_only", SystemBackImePolicy.isComposingSpanActive(0, -1))
    assertFalse("composing_empty_span", SystemBackImePolicy.isComposingSpanActive(2, 2))
    assertTrue("composing_active_start_0", SystemBackImePolicy.isComposingSpanActive(0, 2))
    assertTrue("composing_active_mid", SystemBackImePolicy.isComposingSpanActive(1, 3))

    if (failures > 0) {
        System.err.println("SystemBackImePolicyTest FAILED ($failures failures)")
        kotlin.system.exitProcess(1)
    }
    println("SystemBackImePolicyTest PASSED")
}
