#pragma once

#include <QString>
#include <QStringList>

namespace mvpview::PlatformPath {

// Portable single-component filename limit in UTF-8 bytes.
// APFS, ext4, and NTFS impose a 255-byte / 255-UTF-16-unit per-component cap;
// reserving 40 bytes guarantees companion sidecars (e.g. ".mvpview.json") and
// temporary atomic rename names never exceed the filesystem limit.
inline constexpr qsizetype kMaximumPortableFileNameUtf8Bytes = 215;

// Threshold at which Windows native paths receive the extended-length \\?\ prefix.
inline constexpr qsizetype kWindowsLongPathThreshold = 240;

// Lexically normalize separators, dot segments, Windows extended-length prefixes,
// UNC prefixes, and (on macOS) Unicode NFC composition. Does not touch disk.
[[nodiscard]] QString normalizePath(const QString& path);

// Resolve relative paths via QFileInfo::absoluteFilePath() before normalizePath().
[[nodiscard]] QString normalizeAbsolutePath(const QString& path);

// OS-consistent canonical map/set key:
// - Windows: normalized + Unicode case-folded (NTFS/FAT case-insensitive)
// - macOS:   normalized + NFC (preserves case for case-sensitive APFS volumes)
// - Linux:   normalized exact case
[[nodiscard]] QString canonicalKey(const QString& path);

// Compare two paths for logical equality using canonicalKey(). Empty paths never match.
[[nodiscard]] bool samePath(const QString& left, const QString& right);

// True when candidate equals root or is a descendant inside root.
[[nodiscard]] bool isPathInside(const QString& candidate, const QString& root);

// Path segments from root to path when path is strictly inside root (preserving
// path's original segment casing). Empty when equal or outside root.
[[nodiscard]] QStringList relativePathSegments(const QString& path, const QString& root);

// Format a Windows path with \\?\ or \\?\UNC\ when length >= kWindowsLongPathThreshold.
// Exposed unconditionally so unit tests can verify the formatting on every OS.
[[nodiscard]] QString formatWin32LongPath(const QString& path);

// Returns a native path suitable for low-level OS file APIs (adds \\?\ on Windows
// when needed; returns QDir::toNativeSeparators(path) on POSIX).
[[nodiscard]] QString toWin32LongPath(const QString& path);

} // namespace mvpview::PlatformPath
