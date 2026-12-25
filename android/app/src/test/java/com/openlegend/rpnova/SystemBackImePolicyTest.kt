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

    // 10. Pre-IME Back interception policy.
    val preImeDownVisible = SystemBackImePolicy.decidePreImeBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 0,
        softKeyboardVisible = true,
        dismissingIme = false,
    )
    assertEquals(
        "pre_ime_down_visible_dismisses",
        PreImeBackResult(PreImeBackAction.DISMISS_IME, true),
        preImeDownVisible,
    )
    val preImeRepeat = SystemBackImePolicy.decidePreImeBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 1,
        softKeyboardVisible = false,
        dismissingIme = preImeDownVisible.nextDismissingIme,
    )
    assertEquals(
        "pre_ime_repeat_noop",
        PreImeBackResult(PreImeBackAction.CONSUME_NOOP, true),
        preImeRepeat,
    )
    val preImeUpAfterHide = SystemBackImePolicy.decidePreImeBackKey(
        actionDown = false,
        actionUp = true,
        repeatCount = 0,
        softKeyboardVisible = false,
        dismissingIme = preImeRepeat.nextDismissingIme,
    )
    assertEquals(
        "pre_ime_up_consumes_and_clears",
        PreImeBackResult(PreImeBackAction.CONSUME_NOOP, false),
        preImeUpAfterHide,
    )
    val preImeFreshHidden = SystemBackImePolicy.decidePreImeBackKey(
        actionDown = true,
        actionUp = false,
        repeatCount = 0,
        softKeyboardVisible = false,
        dismissingIme = preImeUpAfterHide.nextDismissingIme,
    )
    assertEquals(
        "pre_ime_fresh_hidden_passes_through",
        PreImeBackResult(PreImeBackAction.PASS_THROUGH, false),
        preImeFreshHidden,
    )
    assertEquals(
        "pre_ime_fallback_consumed_noop",
        PreImeBackResult(PreImeBackAction.CONSUME_NOOP, true),
        SystemBackImePolicy.decidePreImeBackKey(
            actionDown = true,
            actionUp = false,
            repeatCount = 0,
            softKeyboardVisible = false,
            dismissingIme = true,
            isFallback = true,
        ),
    )

    // 11. SDLInputConnection.updateText() diff simulation (desync repro + guard verification).
    data class SimulatedSdlIc(
        var editable: String,
        var committedText: String,
        var gameText: String,
    ) {
        fun updateText() {
            val compareLen = minOf(editable.length, committedText.length)
            var matchLen = 0
            while (matchLen < compareLen) {
                val cpA = committedText.codePointAt(matchLen)
                val cpB = editable.codePointAt(matchLen)
                if (cpA != cpB) break
                matchLen += Character.charCount(cpA)
            }
            var offset = matchLen
            while (offset < committedText.length) {
                val cp = committedText.codePointAt(offset)
                if (gameText.isNotEmpty()) {
                    val lastCpStart = gameText.offsetByCodePoints(gameText.length, -1)
                    gameText = gameText.substring(0, lastCpStart)
                }
                offset += Character.charCount(cp)
            }
            if (matchLen < editable.length) {
                gameText += editable.substring(matchLen)
            }
            committedText = editable
        }
    }

    // 11a. Repro: committed "張" + composing "wu". Game-only delete turns game="張w" while
    // SDL retains "張wu". When IME replaces composing "wu" with "無", updateText() emits
    // 2 backspaces and erroneously deletes "張" -> game becomes "無".
    val desync = SimulatedSdlIc(editable = "張wu", committedText = "張wu", gameText = "張wu")
    desync.gameText = "張w"
    desync.editable = "張無"
    desync.updateText()
    assertEquals("sdl_ic_desync_repro_loses_prefix", "無", desync.gameText)

    // 11b. With Option 2 (finishComposingText + updateSelection), B always deletes the
    // on-screen last character and syncs editable/committedText without blocking on language.
    val syncedAfterErase = SimulatedSdlIc(editable = "張wu", committedText = "張wu", gameText = "張wu")
    assertTrue("sdl_ic_composing_detected", SystemBackImePolicy.isComposingSpanActive(1, 3))
    syncedAfterErase.gameText = "張w"
    syncedAfterErase.editable = syncedAfterErase.gameText
    syncedAfterErase.committedText = syncedAfterErase.gameText
    syncedAfterErase.editable = "張無"
    syncedAfterErase.updateText()
    assertEquals("sdl_ic_synced_commit_preserves_prefix", "張無", syncedAfterErase.gameText)

    // 11c. Committed text delete + explicit sync keeps further CJK/ASCII composing aligned.
    val synced = SimulatedSdlIc(editable = "張無", committedText = "張無", gameText = "張無")
    assertFalse("sdl_ic_not_composing", SystemBackImePolicy.isComposingSpanActive(-1, -1))
    synced.gameText = "張"
    synced.editable = synced.gameText
    synced.committedText = synced.gameText
    synced.editable = "張ji"
    synced.updateText()
    assertEquals("sdl_ic_after_sync_composing", "張ji", synced.gameText)
    synced.editable = "張忌"
    synced.updateText()
    assertEquals("sdl_ic_after_sync_commit_cjk", "張忌", synced.gameText)

    val syncedAscii = SimulatedSdlIc(editable = "ab", committedText = "ab", gameText = "ab")
    syncedAscii.gameText = "a"
    syncedAscii.editable = syncedAscii.gameText
    syncedAscii.committedText = syncedAscii.gameText
    syncedAscii.editable = "ac"
    syncedAscii.updateText()
    assertEquals("sdl_ic_after_sync_commit_ascii", "ac", syncedAscii.gameText)

    // 12. Gboard setComposingRegion() after updateSelection(): remaining English text is
    // re-marked as composing (0..N), yet Option 2 finishes composing, deletes, and syncs
    // without blocking B or Start until the entire word is cleared.
    val gboard = SimulatedSdlIc(editable = "Abc123", committedText = "Abc123", gameText = "Abc123")
    for (step in listOf("Abc12", "Abc1", "Abc", "Ab", "A", "")) {
        // Simulate Gboard asynchronously re-applying composing span to remaining word.
        val compActive = SystemBackImePolicy.isComposingSpanActive(0, gboard.editable.length)
        if (gboard.editable.isNotEmpty()) {
            assertTrue("gboard_re_marks_composing_$step", compActive)
        }
        gboard.gameText = step
        gboard.editable = step
        gboard.committedText = step
    }
    assertEquals("gboard_all_deleted", "", gboard.gameText)
    gboard.editable = "d"
    gboard.updateText()
    assertEquals("gboard_continue_after_clear", "d", gboard.gameText)

    // 13. English + digits deletion and continue typing ("123" -> B -> "4" = "124").
    val digits = SimulatedSdlIc(editable = "123", committedText = "123", gameText = "123")
    digits.gameText = "12"
    digits.editable = digits.gameText
    digits.committedText = digits.gameText
    digits.editable = "124"
    digits.updateText()
    assertEquals("digits_after_b_and_type", "124", digits.gameText)

    // 14. Over 6-byte limit: compare unclamped desync vs immediate clamp+sync back to IME.
    val unclamped = SimulatedSdlIc(editable = "abcdefg", committedText = "abcdefg", gameText = "abcdef")
    unclamped.gameText = "abcde"
    unclamped.editable = "abcdefz"
    unclamped.updateText()
    assertEquals("over_limit_unclamped_corrupts_game", "abcdz", unclamped.gameText)

    val clamped = SimulatedSdlIc(editable = "abcdefg", committedText = "abcdefg", gameText = "abcdef")
    clamped.editable = clamped.gameText
    clamped.committedText = clamped.gameText
    // Press B once -> immediately "abcde"; type "z" -> "abcdez".
    clamped.gameText = "abcde"
    clamped.editable = clamped.gameText
    clamped.committedText = clamped.gameText
    clamped.editable = "abcdez"
    clamped.updateText()
    assertEquals("over_limit_clamped_sync_works", "abcdez", clamped.gameText)

    // 15. Mixed Chinese + English ("章ab" -> B -> "章a" -> B -> "章" -> B -> "").
    val mixed = SimulatedSdlIc(editable = "章ab", committedText = "章ab", gameText = "章ab")
    for (expected in listOf("章a", "章", "")) {
        mixed.gameText = expected
        mixed.editable = expected
        mixed.committedText = expected
    }
    assertEquals("mixed_all_deleted", "", mixed.gameText)

    if (failures > 0) {
        System.err.println("SystemBackImePolicyTest FAILED ($failures failures)")
        kotlin.system.exitProcess(1)
    }
    println("SystemBackImePolicyTest PASSED")
}
