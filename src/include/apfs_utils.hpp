//===----------------------------------------------------------------------===//
//                         DuckDB
//
// apfs_utils.hpp
//
//
//===----------------------------------------------------------------------===//

#pragma once

#include "duckdb.hpp"

#ifdef __APPLE__
#include <sys/stat.h>
#include <pwd.h>
#include <unistd.h>
#endif

namespace duckdb {

//! Get file extension from filename (without the dot)
string ApfsGetFileExtension(const string &filename);

//! Sanitize a byte string so it is valid UTF-8.
//! Invalid byte sequences are replaced with the Unicode replacement character (U+FFFD).
string SanitizeUtf8(const string &input);

//! Convert mode_t to permission string like "rwxr-xr-x"
string ApfsModeToPermissionString(mode_t mode);

//! Get owner username from uid
string ApfsGetOwnerName(uid_t uid);

} // namespace duckdb
