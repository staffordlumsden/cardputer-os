#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {

constexpr size_t kFileServerMaxPath = 192;
constexpr size_t kFileServerMaxName = 127;

// Decodes percent-encoded URL components while rejecting NUL bytes,
// malformed % sequences, and backslashes.
bool urlDecodeSafe(const char* raw, char* out, size_t outCap);

// Normalizes a virtual SD path to a canonical form starting with '/'.
// Rejects '.', '..', '\\', control characters, and oversized paths.
bool normalizeSdPath(const char* rawPath, char* outPath, size_t outCap);

// Validates a single file or directory name (no slashes, no '..', no FAT32 illegal chars).
bool isValidEntryName(const char* name);

// Joins a directory path and an entry name into a canonical SD path.
bool joinSdPath(const char* dirPath, const char* entryName, char* outPath, size_t outCap);

// Computes the parent directory path ('/' for root or top-level entries).
bool parentSdPath(const char* path, char* outParent, size_t outCap);

// Formats a byte count into a compact human-readable string (e.g. "12.4 KB").
void formatByteSize(uint64_t bytes, char* out, size_t outCap);

// Returns an HTTP Content-Type header value for the given filename/path.
const char* guessMimeType(const char* path);

// Escapes a string for safe inclusion inside a JSON string literal.
void jsonEscape(const char* src, char* out, size_t outCap);

// Constant-time string comparison for access-code verification.
bool constantTimeEquals(const char* a, const char* b);

}  // namespace cardputer_os
