#pragma once

#include <cstddef>

namespace cardputer_os {
namespace markdown_editor {

// Validates a single file or directory name (no path separators, traversal,
// control characters, or FAT32-illegal symbols).
bool isValidDocumentName(const char* name);

// Returns true if filename ends with .md or .markdown (case-insensitive).
bool isMarkdownFilename(const char* name);

// Ensures a valid document filename ends with .md (appending ".md" if no
// Markdown extension is already present). Returns false if invalid or too long.
bool ensureMarkdownExtension(const char* input, char* out, size_t outCap);

// Normalizes a directory path and guarantees it stays rooted at /documents.
bool normalizeDocumentDir(const char* rawDir, char* outDir, size_t outCap);

// Joins a /documents directory and a validated entry name into a normalized path.
bool joinDocumentPath(const char* dir, const char* entryName, char* outPath, size_t outCap);

// Computes the parent directory, clamping at /documents.
bool parentDocumentDir(const char* dir, char* outParent, size_t outCap);

// Extracts the final path component (basename) into outName.
void extractBasename(const char* path, char* outName, size_t outCap);

// Generates sibling temporary and backup paths for failure-aware saves.
bool makeTempSavePath(const char* targetPath, char* outTmp, size_t outCap);
bool makeBackupSavePath(const char* targetPath, char* outBak, size_t outCap);

}  // namespace markdown_editor
}  // namespace cardputer_os
