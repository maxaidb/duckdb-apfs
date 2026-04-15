//===----------------------------------------------------------------------===//
//                         DuckDB
//
// apfs_spotlight_scanner.hpp
//
//
//===----------------------------------------------------------------------===//

#pragma once

#include "duckdb.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb {

struct ApfsSpotlightScanBindData : public TableFunctionData {
	string root_path;
	//! Optional: only return files modified after this timestamp (microseconds since epoch)
	int64_t since_timestamp = 0;
	//! Whether since filter is active
	bool has_since = false;
};

struct ApfsSpotlightScanGlobalState : public GlobalTableFunctionState {
	//! Array of spotlight results (opaque pointer to CFArrayRef)
	void *results = nullptr;
	//! Query object (opaque pointer to MDQueryRef)
	void *query = nullptr;
	//! Current index into results
	idx_t current_index = 0;
	//! Total number of results
	idx_t total_count = 0;
	//! Whether scanning is finished
	bool finished = false;

	~ApfsSpotlightScanGlobalState();
};

//! Bind function for apfs_scan with spotlight mode
unique_ptr<FunctionData> ApfsSpotlightScanBind(ClientContext &context, TableFunctionBindInput &input,
                                               vector<LogicalType> &return_types, vector<string> &names);

//! Init function for apfs_scan with spotlight mode
unique_ptr<GlobalTableFunctionState> ApfsSpotlightScanInit(ClientContext &context, TableFunctionInitInput &input);

//! Scan function for apfs_scan with spotlight mode
void ApfsSpotlightScanFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output);

// --- apfs_search ---

struct ApfsSearchBindData : public TableFunctionData {
	string keyword;
};

struct ApfsSearchGlobalState : public GlobalTableFunctionState {
	void *results = nullptr;
	void *query = nullptr;
	idx_t current_index = 0;
	idx_t total_count = 0;
	bool finished = false;

	~ApfsSearchGlobalState();
};

//! Bind function for apfs_search
unique_ptr<FunctionData> ApfsSearchBind(ClientContext &context, TableFunctionBindInput &input,
                                        vector<LogicalType> &return_types, vector<string> &names);

//! Init function for apfs_search
unique_ptr<GlobalTableFunctionState> ApfsSearchInit(ClientContext &context, TableFunctionInitInput &input);

//! Scan function for apfs_search
void ApfsSearchFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output);

} // namespace duckdb
