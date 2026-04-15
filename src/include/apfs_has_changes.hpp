//===----------------------------------------------------------------------===//
//                         DuckDB
//
// apfs_has_changes.hpp
//
//
//===----------------------------------------------------------------------===//

#pragma once

#include "duckdb.hpp"
#include "duckdb/function/scalar_function.hpp"

namespace duckdb {

//! Create the apfs_has_changes scalar function
ScalarFunction CreateApfsHasChangesFunction();

} // namespace duckdb
