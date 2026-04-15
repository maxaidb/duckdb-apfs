#include "duckdb/function/table_function.hpp"
#include "duckdb/function/function_set.hpp"
#include "duckdb/main/extension/extension_loader.hpp"

#include "apfs_extension.hpp"
#include "apfs_fts_scanner.hpp"
#include "apfs_spotlight_scanner.hpp"
#include "apfs_has_changes.hpp"

namespace duckdb {

//! Helper: define the column schema shared by apfs_scan and apfs_search
static void DefineApfsColumns(vector<LogicalType> &return_types, vector<string> &names) {
	names.emplace_back("path");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("name");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("extension");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("size");
	return_types.emplace_back(LogicalType::BIGINT);

	names.emplace_back("file_type");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("modified_at");
	return_types.emplace_back(LogicalType::TIMESTAMP);

	names.emplace_back("created_at");
	return_types.emplace_back(LogicalType::TIMESTAMP);

	names.emplace_back("accessed_at");
	return_types.emplace_back(LogicalType::TIMESTAMP);

	names.emplace_back("permissions");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("owner");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("depth");
	return_types.emplace_back(LogicalType::INTEGER);
}

//! Unified bind for apfs_scan: dispatches to fts or spotlight based on mode parameter
static unique_ptr<FunctionData> ApfsScanBindInternal(ClientContext &context, TableFunctionBindInput &input,
                                                     vector<LogicalType> &return_types, vector<string> &names,
                                                     const string &mode_str) {
	auto path = input.inputs[0].GetValue<string>();
	string mode = mode_str;

	if (mode != "fts" && mode != "spotlight") {
		throw InvalidInputException("Invalid mode '%s' for apfs_scan. Expected 'fts' or 'spotlight'", mode);
	}

	DefineApfsColumns(return_types, names);

	// Check for 'since' named parameter
	int64_t since_timestamp = 0;
	bool has_since = false;
	auto it = input.named_parameters.find("since");
	if (it != input.named_parameters.end()) {
		if (mode != "spotlight") {
			throw InvalidInputException("apfs_scan: 'since' parameter is only supported in 'spotlight' mode");
		}
		since_timestamp = it->second.GetValue<timestamp_t>().value;
		has_since = true;
	}

	if (mode == "spotlight") {
		auto bind_data = make_uniq<ApfsSpotlightScanBindData>();
		bind_data->root_path = path;
		bind_data->since_timestamp = since_timestamp;
		bind_data->has_since = has_since;
		return std::move(bind_data);
	} else {
		auto bind_data = make_uniq<ApfsFtsScanBindData>();
		bind_data->root_path = path;
		return std::move(bind_data);
	}
}

//! Bind for apfs_scan(path) — default mode is "fts"
static unique_ptr<FunctionData> ApfsScanBindOneArg(ClientContext &context, TableFunctionBindInput &input,
                                                   vector<LogicalType> &return_types, vector<string> &names) {
	return ApfsScanBindInternal(context, input, return_types, names, "fts");
}

//! Bind for apfs_scan(path, mode) — explicit mode
static unique_ptr<FunctionData> ApfsScanBindTwoArgs(ClientContext &context, TableFunctionBindInput &input,
                                                    vector<LogicalType> &return_types, vector<string> &names) {
	auto mode = input.inputs[1].GetValue<string>();
	return ApfsScanBindInternal(context, input, return_types, names, mode);
}

//! Unified init for apfs_scan
static unique_ptr<GlobalTableFunctionState> ApfsScanInit(ClientContext &context, TableFunctionInitInput &input) {
	auto &bind_data = input.bind_data->Cast<TableFunctionData>();

	// Check if this is a spotlight bind data or fts bind data
	if (dynamic_cast<const ApfsSpotlightScanBindData *>(&bind_data)) {
		return ApfsSpotlightScanInit(context, input);
	} else {
		return ApfsFtsScanInit(context, input);
	}
}

//! Unified scan for apfs_scan
static void ApfsScanFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	auto &bind_data = data.bind_data->Cast<TableFunctionData>();

	if (dynamic_cast<const ApfsSpotlightScanBindData *>(&bind_data)) {
		ApfsSpotlightScanFunction(context, data, output);
	} else {
		ApfsFtsScanFunction(context, data, output);
	}
}

//! Bind for apfs_search
static unique_ptr<FunctionData> ApfsSearchBindWrapper(ClientContext &context, TableFunctionBindInput &input,
                                                      vector<LogicalType> &return_types, vector<string> &names) {
	DefineApfsColumns(return_types, names);
	return ApfsSearchBind(context, input, return_types, names);
}

static void LoadInternal(ExtensionLoader &loader) {
	// Register apfs_scan with two overloads:
	// apfs_scan(path VARCHAR) — default fts mode
	// apfs_scan(path VARCHAR, mode VARCHAR) — explicit mode
	// Both support named parameter: since => TIMESTAMP
	TableFunctionSet scan_set("apfs_scan");

	TableFunction scan_one_arg("apfs_scan", {LogicalType::VARCHAR}, ApfsScanFunction, ApfsScanBindOneArg,
	                           ApfsScanInit);
	scan_one_arg.named_parameters["since"] = LogicalType::TIMESTAMP;
	scan_set.AddFunction(scan_one_arg);

	TableFunction scan_two_args("apfs_scan", {LogicalType::VARCHAR, LogicalType::VARCHAR}, ApfsScanFunction,
	                            ApfsScanBindTwoArgs, ApfsScanInit);
	scan_two_args.named_parameters["since"] = LogicalType::TIMESTAMP;
	scan_set.AddFunction(scan_two_args);

	loader.RegisterFunction(scan_set);

	// Register apfs_search(keyword VARCHAR)
	TableFunction search_func("apfs_search", {LogicalType::VARCHAR}, ApfsSearchFunction, ApfsSearchBindWrapper,
	                          ApfsSearchInit);
	loader.RegisterFunction(search_func);

	// Register apfs_has_changes(path VARCHAR, since TIMESTAMP) → BOOLEAN
	loader.RegisterFunction(CreateApfsHasChangesFunction());
}

void ApfsExtension::Load(ExtensionLoader &loader) {
	LoadInternal(loader);
}

std::string ApfsExtension::Name() {
	return "apfs";
}

std::string ApfsExtension::Version() const {
#ifdef EXT_VERSION_APFS
	return EXT_VERSION_APFS;
#else
	return "";
#endif
}

} // namespace duckdb

extern "C" {

DUCKDB_CPP_EXTENSION_ENTRY(apfs, loader) {
	duckdb::LoadInternal(loader);
}
}
