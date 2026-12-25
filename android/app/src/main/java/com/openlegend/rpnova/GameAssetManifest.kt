package com.openlegend.rpnova

data class SourceFileInfo(
    val id: String,
    val name: String,
    val sizeBytes: Long,
)

data class DirectoryScanCandidate(
    val depth: Int,
    val pathLabel: String,
    val resolvedPath: String?,
    val files: List<SourceFileInfo>,
)

data class PlannedCopyFile(
    val source: SourceFileInfo,
    val canonicalName: String,
)

data class AssetAuditResult(
    val matchedFiles: List<PlannedCopyFile>,
    val missingRequired: List<String>,
    val missingOptional: List<String>,
    val totalCopyBytes: Long,
) {
    val hasAllRequired: Boolean
        get() = missingRequired.isEmpty()

    val hasMissingOptional: Boolean
        get() = missingOptional.isNotEmpty()
}

/**
 * Authoritative asset manifest derived from C++ runtime file reads:
 * - DataRoot::read / PackedArchive / save_slot.cpp / asset_file_names.cpp / legacy_audio.cpp
 * - Cross-checked read-only against the original DOS data folder and Nova /sdcard/OpenLegend/data/
 *
 * All matching is case-insensitive. Non-manifest files (DOS drivers, .BAT/.EXE, old saves R/S/D)
 * are never included or copied.
 */
object GameAssetManifest {
    // 43 fixed required files (includes Z.COM because folder selection checks Z.COM + Z.DAT).
    private val fixedRequiredFiles: List<String> = listOf(
        "3_SHADOW.MSK",
        "4_SHADOW.MSK",
        "ALLDEF.GRP",
        "ALLDEF.IDX",
        "ALLSIN.GRP",
        "ALLSIN.IDX",
        "BUILDING.002",
        "BUILDX.002",
        "BUILDY.002",
        "CFONT",
        "CLOUD.GRP",
        "CLOUD.IDX",
        "DEAD.BIG",
        "EARTH.002",
        "EFT.GRP",
        "EFT.IDX",
        "ENDCOL.COL",
        "ENDWORD.GRP",
        "ENDWORD.IDX",
        "FONT3.C16",
        "FONT3.E16",
        "HDGRP.GRP",
        "HDGRP.IDX",
        "KDEF.GRP",
        "KDEF.IDX",
        "KEND.GRP",
        "KEND.IDX",
        "MMAP.COL",
        "MMAP.GRP",
        "MMAP.IDX",
        "RANGER.GRP",
        "RANGER.IDX",
        "SURFACE.002",
        "TALK.GRP",
        "TALK.IDX",
        "TITLE.BIG",
        "TITLE.GRP",
        "TITLE.IDX",
        "WAR.STA",
        "WARFLD.GRP",
        "WARFLD.IDX",
        "Z.COM",
        "Z.DAT",
    )

    // Exact FIGHTnnn IDs present in original DOS data and Nova data (92 pairs).
    private val fightIds: List<Int> =
        (0..29).toList() +
            (31..38).toList() +
            (43..51).toList() +
            (53..65).toList() +
            (67..71).toList() +
            (76..88).toList() +
            (90..102).toList() +
            listOf(109)

    val requiredFiles: Set<String> = buildSet {
        addAll(fixedRequiredFiles)
        for (i in 0..83) {
            val id = i.toString().padStart(3, '0')
            add("SDX$id")
            add("SMP$id")
        }
        for (i in 0..25) {
            val id = i.toString().padStart(3, '0')
            add("WDX$id")
            add("WMP$id")
        }
        for (i in fightIds) {
            val id = i.toString().padStart(3, '0')
            add("FIGHT$id.IDX")
            add("FIGHT$id.GRP")
        }
    }

    val optionalFiles: Set<String> = buildSet {
        for (i in 1..24) {
            val id = i.toString().padStart(2, '0')
            add("GAME$id.XMI")
        }
        for (i in 0..23) {
            val id = i.toString().padStart(2, '0')
            add("ATK$id.WAV")
        }
        for (i in 0..52) {
            val id = i.toString().padStart(2, '0')
            add("E$id.WAV")
        }
    }

    private val requiredByLower: Map<String, String> =
        requiredFiles.associateBy { it.lowercase() }

    private val optionalByLower: Map<String, String> =
        optionalFiles.associateBy { it.lowercase() }

    private val allByLower: Map<String, String> =
        requiredByLower + optionalByLower

    // Fallback conservative estimate when a SAF provider reports unknown/zero file size.
    const val ESTIMATED_TOTAL_REQUIRED_BYTES: Long = 102L * 1024L * 1024L

    fun canonicalNameFor(fileName: String): String? {
        return allByLower[fileName.lowercase()]
    }

    fun hasAllRequiredFiles(fileNames: Collection<String>): Boolean {
        val present = fileNames.map { it.lowercase() }.toSet()
        return requiredByLower.keys.all { it in present }
    }

    fun inspectFileEntries(entries: List<SourceFileInfo>): AssetAuditResult {
        val matchedByCanonical = linkedMapOf<String, SourceFileInfo>()
        for (entry in entries) {
            val canonical = allByLower[entry.name.lowercase()] ?: continue
            if (canonical !in matchedByCanonical) {
                matchedByCanonical[canonical] = entry
            }
        }

        val matchedFiles = matchedByCanonical.entries
            .sortedBy { it.key }
            .map { (canonical, source) -> PlannedCopyFile(source = source, canonicalName = canonical) }

        val missingRequired = requiredFiles
            .filter { it !in matchedByCanonical }
            .sorted()

        val missingOptional = optionalFiles
            .filter { it !in matchedByCanonical }
            .sorted()

        var sizeSum = 0L
        var unknownSizeSeen = false
        for (item in matchedFiles) {
            if (item.source.sizeBytes > 0L) {
                sizeSum += item.source.sizeBytes
            } else {
                unknownSizeSeen = true
            }
        }
        val totalCopyBytes = if (unknownSizeSeen && sizeSum < ESTIMATED_TOTAL_REQUIRED_BYTES) {
            ESTIMATED_TOTAL_REQUIRED_BYTES
        } else {
            sizeSum
        }

        return AssetAuditResult(
            matchedFiles = matchedFiles,
            missingRequired = missingRequired,
            missingOptional = missingOptional,
            totalCopyBytes = totalCopyBytes,
        )
    }

    fun selectBestSourceDirectory(candidates: List<DirectoryScanCandidate>): DirectoryScanCandidate? {
        if (candidates.isEmpty()) return null
        val eligible = candidates.filter { it.depth in 0..2 }
        if (eligible.isEmpty()) return null

        val withZFiles = eligible.filter { candidate ->
            val lowerNames = candidate.files.map { it.name.lowercase() }.toSet()
            "z.com" in lowerNames && "z.dat" in lowerNames
        }
        if (withZFiles.isNotEmpty()) {
            return withZFiles.minWithOrNull(
                compareBy<DirectoryScanCandidate> { it.depth }
                    .thenByDescending { countMatchedRequired(it.files) },
            )
        }

        val bestMatch = eligible.maxWithOrNull(
            compareBy<DirectoryScanCandidate> { countMatchedRequired(it.files) }
                .thenBy { -it.depth },
        )
        return bestMatch
    }

    private fun countMatchedRequired(files: List<SourceFileInfo>): Int {
        val lowerNames = files.map { it.name.lowercase() }.toSet()
        return requiredByLower.keys.count { it in lowerNames }
    }
}
