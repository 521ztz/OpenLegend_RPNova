package com.openlegend.rpnova

import java.io.ByteArrayInputStream
import java.io.File
import java.nio.file.Files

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

private fun allRequiredEntries(lowercase: Boolean = false): List<SourceFileInfo> {
    return GameAssetManifest.requiredFiles.sorted().mapIndexed { idx, name ->
        val display = if (lowercase) name.lowercase() else name
        SourceFileInfo(id = "req-$idx", name = display, sizeBytes = 100L + idx)
    }
}

private fun allOptionalEntries(): List<SourceFileInfo> {
    return GameAssetManifest.optionalFiles.sorted().mapIndexed { idx, name ->
        SourceFileInfo(id = "opt-$idx", name = name, sizeBytes = 50L + idx)
    }
}

private fun makeCandidate(
    kind: StorageKind,
    rootPath: String,
    complete: Boolean,
    availableBytes: Long = 10L * 1024L * 1024L * 1024L,
    latestSaveEpochMs: Long? = null,
): StorageCandidate {
    val label = when (kind) {
        StorageKind.INTERNAL -> "機內儲存空間"
        StorageKind.SD_CARD -> "記憶卡"
        StorageKind.APP_PRIVATE -> "舊版 App 專用空間"
    }
    return StorageCandidate(
        kind = kind,
        rootPath = rootPath,
        displayName = label,
        availableBytes = availableBytes,
        hasCompleteData = complete,
        latestSaveEpochMs = latestSaveEpochMs,
    )
}

fun main() {
    // 1. Manifest counts & disjointness.
    assertEquals("manifest_required_count", 447, GameAssetManifest.requiredFiles.size)
    assertEquals("manifest_optional_count", 101, GameAssetManifest.optionalFiles.size)
    assertTrue(
        "manifest_disjoint",
        GameAssetManifest.requiredFiles.intersect(GameAssetManifest.optionalFiles).isEmpty(),
    )

    // 2. Audit: case-insensitive, ignores old saves & extra DOS files.
    val withExtras = allRequiredEntries(lowercase = true) + allOptionalEntries() + listOf(
        SourceFileInfo("save-r1", "R1.GRP", 114242L),
        SourceFileInfo("save-s1", "S1.GRP", 4915200L),
        SourceFileInfo("save-d1", "D1.GRP", 440000L),
        SourceFileInfo("dos-exe", "LEGENDX.EXE", 1438720L),
        SourceFileInfo("dos-bat", "PLAY.BAT", 36L),
        SourceFileInfo("dos-mdi", "ADLIB.MDI", 14986L),
    )
    val fullAudit = GameAssetManifest.inspectFileEntries(withExtras)
    assertTrue("audit_full_has_all_required", fullAudit.hasAllRequired)
    assertFalse("audit_full_no_missing_optional", fullAudit.hasMissingOptional)
    assertEquals("audit_full_matched_count", 548, fullAudit.matchedFiles.size)
    assertFalse(
        "audit_excludes_saves_and_dos",
        fullAudit.matchedFiles.any {
            it.canonicalName in setOf("R1.GRP", "S1.GRP", "D1.GRP", "LEGENDX.EXE", "PLAY.BAT", "ADLIB.MDI")
        },
    )

    // 3. Audit: missing required files vs missing optional files.
    val missingReq = allRequiredEntries().filterNot { it.name in setOf("TITLE.BIG", "WAR.STA") }
    val missingReqAudit = GameAssetManifest.inspectFileEntries(missingReq)
    assertFalse("audit_missing_req_blocked", missingReqAudit.hasAllRequired)
    assertEquals("audit_missing_req_list", listOf("TITLE.BIG", "WAR.STA"), missingReqAudit.missingRequired)

    val missingOpt = allRequiredEntries() + allOptionalEntries().filterNot { it.name == "GAME01.XMI" }
    val missingOptAudit = GameAssetManifest.inspectFileEntries(missingOpt)
    assertTrue("audit_missing_opt_has_req", missingOptAudit.hasAllRequired)
    assertTrue("audit_missing_opt_flagged", missingOptAudit.hasMissingOptional)
    assertEquals("audit_missing_opt_list", listOf("GAME01.XMI"), missingOptAudit.missingOptional)

    // 4. Depth 0..2 source directory selection.
    val depth0Wrapper = DirectoryScanCandidate(0, "root", "/storage/emulated/0/Download", emptyList())
    val depth2Valid = DirectoryScanCandidate(2, "sub/game", "/storage/emulated/0/Download/sub/game", allRequiredEntries())
    val depth3TooDeep = DirectoryScanCandidate(3, "a/b/c", "/storage/emulated/0/Download/a/b/c", allRequiredEntries())
    assertEquals(
        "scan_picks_depth2",
        depth2Valid,
        GameAssetManifest.selectBestSourceDirectory(listOf(depth0Wrapper, depth2Valid, depth3TooDeep)),
    )
    assertEquals(
        "scan_ignores_depth3_only",
        null,
        GameAssetManifest.selectBestSourceDirectory(listOf(depth3TooDeep)),
    )
    val depth1PartialNoZ = DirectoryScanCandidate(
        1,
        "partial",
        "/storage/emulated/0/partial",
        allRequiredEntries().filterNot { it.name in setOf("Z.COM", "Z.DAT") },
    )
    val pickedPartial = GameAssetManifest.selectBestSourceDirectory(listOf(depth0Wrapper, depth1PartialNoZ))
    assertEquals("scan_picks_best_partial_when_z_missing", depth1PartialNoZ, pickedPartial)
    val partialAudit = GameAssetManifest.inspectFileEntries(pickedPartial!!.files)
    assertEquals("scan_partial_lists_z_files", listOf("Z.COM", "Z.DAT"), partialAudit.missingRequired)

    // 5. StoragePolicy decision matrix.
    val internalPath = "/sdcard/OpenLegend"
    val sdPath = "/storage/TEST-SD/OpenLegend"
    val privatePath = "/storage/emulated/0/Android/data/com.openlegend.rpnova/files/OpenLegend"

    // 5a. Saved internal ready -> LaunchGame.
    assertEquals(
        "policy_saved_internal_ready",
        StartupDecision.LaunchGame(internalPath, StorageKind.INTERNAL),
        StoragePolicy.resolveStartupDecision(
            saved = SavedLocation(internalPath, StorageKind.INTERNAL),
            internal = makeCandidate(StorageKind.INTERNAL, internalPath, complete = true),
            sdCards = emptyList(),
            legacyAppPrivate = null,
            supportsSdCard = true,
        ),
    )

    // 5b. Saved SD card missing -> MissingSdCard (never auto-switch to internal!).
    assertEquals(
        "policy_saved_sd_missing_blocks_auto_switch",
        StartupDecision.MissingSdCard(sdPath),
        StoragePolicy.resolveStartupDecision(
            saved = SavedLocation(sdPath, StorageKind.SD_CARD),
            internal = makeCandidate(StorageKind.INTERNAL, internalPath, complete = true),
            sdCards = emptyList(),
            legacyAppPrivate = null,
            supportsSdCard = true,
        ),
    )

    // 5c. No saved pref, only legacy App-Private complete -> LaunchGame.
    assertEquals(
        "policy_legacy_app_private_readable",
        StartupDecision.LaunchGame(privatePath, StorageKind.APP_PRIVATE),
        StoragePolicy.resolveStartupDecision(
            saved = null,
            internal = makeCandidate(StorageKind.INTERNAL, internalPath, complete = false),
            sdCards = emptyList(),
            legacyAppPrivate = makeCandidate(StorageKind.APP_PRIVATE, privatePath, complete = true),
            supportsSdCard = true,
        ),
    )

    // 5d. No saved pref, both internal & SD complete -> ChooseExistingData with save times.
    val internalReady = makeCandidate(StorageKind.INTERNAL, internalPath, complete = true, latestSaveEpochMs = 1000L)
    val sdReady = makeCandidate(StorageKind.SD_CARD, sdPath, complete = true, latestSaveEpochMs = 2000L)
    val bothReadyDecision = StoragePolicy.resolveStartupDecision(
        saved = null,
        internal = internalReady,
        sdCards = listOf(sdReady),
        legacyAppPrivate = null,
        supportsSdCard = true,
    )
    assertEquals(
        "policy_both_ready_choose_existing",
        StartupDecision.ChooseExistingData(listOf(internalReady, sdReady)),
        bothReadyDecision,
    )

    // 5e. No data, SD card present -> ChooseNewLocation (no APP_PRIVATE option).
    val internalEmpty = makeCandidate(StorageKind.INTERNAL, internalPath, complete = false)
    val sdEmpty = makeCandidate(StorageKind.SD_CARD, sdPath, complete = false)
    val newLocDecision = StoragePolicy.resolveStartupDecision(
        saved = null,
        internal = internalEmpty,
        sdCards = listOf(sdEmpty),
        legacyAppPrivate = makeCandidate(StorageKind.APP_PRIVATE, privatePath, complete = false),
        supportsSdCard = true,
    )
    assertEquals(
        "policy_new_location_excludes_app_private",
        StartupDecision.ChooseNewLocation(listOf(internalEmpty, sdEmpty)),
        newLocDecision,
    )

    // 5f. No data, no SD card (or API < 30) -> SelectSourceFolder(internal) directly.
    assertEquals(
        "policy_no_sd_direct_internal",
        StartupDecision.SelectSourceFolder(internalEmpty),
        StoragePolicy.resolveStartupDecision(
            saved = null,
            internal = internalEmpty,
            sdCards = emptyList(),
            legacyAppPrivate = null,
            supportsSdCard = true,
        ),
    )
    assertEquals(
        "policy_api_under_30_internal_only",
        StartupDecision.SelectSourceFolder(internalEmpty),
        StoragePolicy.resolveStartupDecision(
            saved = null,
            internal = internalEmpty,
            sdCards = listOf(sdEmpty),
            legacyAppPrivate = null,
            supportsSdCard = false,
        ),
    )

    // 6. Path normalization & space check.
    assertTrue(
        "path_alias_sdcard_emulated",
        StoragePolicy.isSameDirectoryPath("/sdcard/OpenLegend/data", "/storage/emulated/0/OpenLegend/data/"),
    )
    assertFalse(
        "space_check_insufficient",
        StoragePolicy.hasSufficientSpace(120L * 1024L * 1024L, 102L * 1024L * 1024L),
    )
    assertTrue(
        "space_check_sufficient",
        StoragePolicy.hasSufficientSpace(140L * 1024L * 1024L, 102L * 1024L * 1024L),
    )

    // 7. SafeDataCopier tests on isolated temp directory.
    val tempRoot = Files.createTempDirectory("openlegend_setup_test_").toFile()
    try {
        val targetRoot = File(tempRoot, "target")
        val saveDir = File(targetRoot, "save").apply { mkdirs() }
        val saveMarker = File(saveDir, "R1.GRP").apply { writeText("ORIGINAL_SAVE") }
        val configFile = File(targetRoot, "openlegend.toml").apply { writeText("custom = true\n") }
        val defaultConfigFile = File(targetRoot, "openlegend.default.toml").apply { writeText("swap_ab = true\n") }

        val payloads = linkedMapOf<String, ByteArray>()
        val planned = allRequiredEntries().map { entry ->
            val bytes = ("data-${entry.name}").toByteArray(Charsets.UTF_8)
            payloads[entry.id] = bytes
            PlannedCopyFile(source = entry.copy(sizeBytes = bytes.size.toLong()), canonicalName = entry.name)
        }

        // 7a. Same source and destination -> refuses self-copy, touches nothing.
        val sameOutcome = SafeDataCopier.copyToDataSafely(
            targetRoot = targetRoot,
            sourceResolvedPath = File(targetRoot, "data").absolutePath,
            filesToCopy = planned,
            openStream = { throw AssertionError("must not open stream for self-copy") },
        )
        assertEquals("copier_same_source_dest", CopyOutcome.SameAsDestination, sameOutcome)
        assertEquals("copier_save_untouched_self", "ORIGINAL_SAVE", saveMarker.readText())

        // 7b. Interrupted copy (failure on 10th file) -> cleans staging, preserves no partial data/.
        var opened = 0
        val failOutcome = SafeDataCopier.copyToDataSafely(
            targetRoot = targetRoot,
            sourceResolvedPath = File(tempRoot, "source").absolutePath,
            filesToCopy = planned,
            openStream = { src ->
                opened += 1
                if (opened == 10) throw RuntimeException("simulated power loss")
                ByteArrayInputStream(payloads.getValue(src.id))
            },
        )
        assertTrue("copier_interrupted_fails", failOutcome is CopyOutcome.Failed)
        assertFalse("copier_interrupted_no_data_dir", File(targetRoot, "data").exists())
        assertFalse("copier_interrupted_staging_cleaned", File(targetRoot, "data.staging").exists())

        // 7c. Stale data.staging from prior hard crash -> retry succeeds cleanly.
        val staleStaging = File(targetRoot, "data.staging").apply { mkdirs() }
        File(staleStaging, "Z.COM").writeText("CORRUPT")
        assertFalse(
            "copier_stale_staging_not_complete",
            GameAssetManifest.hasAllRequiredFiles(File(targetRoot, "data").list()?.toList().orEmpty()),
        )

        val okOutcome = SafeDataCopier.copyToDataSafely(
            targetRoot = targetRoot,
            sourceResolvedPath = File(tempRoot, "source").absolutePath,
            filesToCopy = planned,
            openStream = { src -> ByteArrayInputStream(payloads.getValue(src.id)) },
        )
        assertTrue("copier_retry_succeeds", okOutcome is CopyOutcome.Success)
        assertEquals("copier_retry_count", 447, (okOutcome as CopyOutcome.Success).copiedCount)
        assertFalse("copier_staging_gone_after_swap", File(targetRoot, "data.staging").exists())
        assertTrue(
            "copier_data_complete",
            GameAssetManifest.hasAllRequiredFiles(File(targetRoot, "data").list()?.toList().orEmpty()),
        )

        // 7d. Failure when replacing an existing complete data/ preserves old data/ AND saves/configs.
        val zCom = File(targetRoot, "data/Z.COM")
        val originalZComBytes = zCom.readBytes()
        var openedSecond = 0
        val replaceFail = SafeDataCopier.copyToDataSafely(
            targetRoot = targetRoot,
            sourceResolvedPath = File(tempRoot, "source").absolutePath,
            filesToCopy = planned,
            openStream = { src ->
                openedSecond += 1
                if (openedSecond == 5) throw RuntimeException("mid-replace failure")
                ByteArrayInputStream(payloads.getValue(src.id))
            },
        )
        assertTrue("copier_replace_fail_reported", replaceFail is CopyOutcome.Failed)
        assertTrue("copier_old_data_preserved", zCom.readBytes().contentEquals(originalZComBytes))
        assertEquals("copier_save_preserved", "ORIGINAL_SAVE", saveMarker.readText())
        assertEquals("copier_config_preserved", "custom = true\n", configFile.readText())
        assertEquals("copier_default_config_preserved", "swap_ab = true\n", defaultConfigFile.readText())

        // 7e. Cancelled copy cleans staging and preserves existing data/.
        val cancelOutcome = SafeDataCopier.copyToDataSafely(
            targetRoot = targetRoot,
            sourceResolvedPath = File(tempRoot, "source").absolutePath,
            filesToCopy = planned,
            openStream = { src -> ByteArrayInputStream(payloads.getValue(src.id)) },
            isCancelled = { true },
        )
        assertEquals("copier_cancelled", CopyOutcome.Cancelled, cancelOutcome)
        assertFalse("copier_cancel_staging_cleaned", File(targetRoot, "data.staging").exists())
        assertTrue("copier_cancel_preserves_old_data", zCom.readBytes().contentEquals(originalZComBytes))
    } finally {
        tempRoot.deleteRecursively()
    }

    if (failures > 0) {
        System.err.println("SetupFlowTest FAILED ($failures failures)")
        kotlin.system.exitProcess(1)
    }
    println("SetupFlowTest PASSED")
}
