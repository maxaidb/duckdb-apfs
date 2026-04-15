//===----------------------------------------------------------------------===//
//                         DuckDB
//
// apfs_fts_scanner.hpp
//
//
//===----------------------------------------------------------------------===//

#pragma once

#include "duckdb.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb {

struct ApfsFtsScanBindData : public TableFunctionData {
	string root_path;
};

struct ApfsFtsScanGlobalState : public GlobalTableFunctionState {
	//! FTS handle from fts_open
	void *fts_handle = nullptr;
	//! Whether scanning is finished
	bool finished = false;

	~ApfsFtsScanGlobalState();
};

//! Bind function for apfs_scan with fts mode
unique_ptr<FunctionData> ApfsFtsScanBind(ClientContext &context, TableFunctionBindInput &input,
                                         vector<LogicalType> &return_types, vector<string> &names);

//! Init function for apfs_scan with fts mode
unique_ptr<GlobalTableFunctionState> ApfsFtsScanInit(ClientContext &context, TableFunctionInitInput &input);

//! Scan function for apfs_scan with fts mode
void ApfsFtsScanFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output);

} // namespace duckdb
