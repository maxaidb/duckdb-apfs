#include "apfs_spotlight_scanner.hpp"
#include "apfs_utils.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/types/timestamp.hpp"

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <sys/stat.h>
#include <pwd.h>
#include <unistd.h>
#endif

#include <cstring>
#include <ctime>

namespace duckdb {

#ifdef __APPLE__

//! Helper: convert CFStringRef to std::string (sanitized to valid UTF-8)
static string CFStringToString(CFStringRef cf_str) {
	if (!cf_str) {
		return "";
	}
	CFIndex length = CFStringGetLength(cf_str);
	CFIndex max_size = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1;
	string result(static_cast<size_t>(max_size), '\0');
	if (CFStringGetCString(cf_str, &result[0], max_size, kCFStringEncodingUTF8)) {
		result.resize(strlen(result.c_str()));
		return SanitizeUtf8(result);
	}
	return "";
}

//! Helper: convert CFDateRef to DuckDB timestamp
static Value CFDateToTimestamp(CFDateRef cf_date) {
	if (!cf_date) {
		return Value();
	}
	// CFAbsoluteTime is seconds since 2001-01-01 00:00:00 UTC
	// Unix epoch is 1970-01-01, difference is 978307200 seconds
	static constexpr double CF_TO_UNIX_OFFSET = 978307200.0;
	double abs_time = CFDateGetAbsoluteTime(cf_date);
	double unix_time = abs_time + CF_TO_UNIX_OFFSET;
	int64_t micros = static_cast<int64_t>(unix_time * Interval::MICROS_PER_SEC);
	return Value::TIMESTAMP(timestamp_t(micros));
}

//! Helper: compute depth relative to root path
static int32_t ComputeDepth(const string &full_path, const string &root_path) {
	if (full_path.size() <= root_path.size()) {
		return 0;
	}
	string relative = full_path.substr(root_path.size());
	if (!relative.empty() && relative[0] == '/') {
		relative = relative.substr(1);
	}
	int32_t depth = 0;
	for (char c : relative) {
		if (c == '/') {
			depth++;
		}
	}
	return depth;
}

//! Run an MDQuery and store results in state
static void RunMDQuery(const string &query_string, const string &scope_path, void *&out_query, idx_t &out_count) {
	CFStringRef query_cf = CFStringCreateWithCString(kCFAllocatorDefault, query_string.c_str(), kCFStringEncodingUTF8);
	if (!query_cf) {
		throw IOException("apfs: failed to create query string");
	}

	MDQueryRef md_query = MDQueryCreate(kCFAllocatorDefault, query_cf, nullptr, nullptr);
	CFRelease(query_cf);

	if (!md_query) {
		throw IOException("apfs: failed to create MDQuery");
	}

	// Set search scope if path is specified and not root
	if (!scope_path.empty() && scope_path != "/") {
		CFStringRef scope_cf =
		    CFStringCreateWithCString(kCFAllocatorDefault, scope_path.c_str(), kCFStringEncodingUTF8);
		if (scope_cf) {
			CFURLRef scope_url =
			    CFURLCreateWithFileSystemPath(kCFAllocatorDefault, scope_cf, kCFURLPOSIXPathStyle, true);
			CFRelease(scope_cf);
			if (scope_url) {
				CFArrayRef scopes =
				    CFArrayCreate(kCFAllocatorDefault, (const void **)&scope_url, 1, &kCFTypeArrayCallBacks);
				if (scopes) {
					MDQuerySetSearchScope(md_query, scopes, 0);
					CFRelease(scopes);
				}
				CFRelease(scope_url);
			}
		}
	}

	// Execute synchronously
	Boolean success = MDQueryExecute(md_query, kMDQuerySynchronous);
	if (!success) {
		CFRelease(md_query);
		throw IOException("apfs: MDQuery execution failed");
	}

	out_query = md_query;
	out_count = static_cast<idx_t>(MDQueryGetResultCount(static_cast<MDQueryRef>(md_query)));
}

//! Fill a row from an MDItem
static void FillRowFromMDItem(MDItemRef item, const string &root_path, DataChunk &output, idx_t row) {
	// Get path
	CFStringRef cf_path = (CFStringRef)MDItemCopyAttribute(item, kMDItemPath);
	string full_path = cf_path ? CFStringToString(cf_path) : "";
	if (cf_path) {
		CFRelease(cf_path);
	}

	// Get filename
	CFStringRef cf_name = (CFStringRef)MDItemCopyAttribute(item, kMDItemFSName);
	string file_name = cf_name ? CFStringToString(cf_name) : "";
	if (cf_name) {
		CFRelease(cf_name);
	}

	string extension = ApfsGetFileExtension(file_name);

	// Get size
	CFNumberRef cf_size = (CFNumberRef)MDItemCopyAttribute(item, kMDItemFSSize);
	int64_t file_size = 0;
	if (cf_size) {
		CFNumberGetValue(cf_size, kCFNumberSInt64Type, &file_size);
		CFRelease(cf_size);
	}

	// Determine file type from content type
	CFStringRef cf_content_type = (CFStringRef)MDItemCopyAttribute(item, kMDItemContentType);
	string file_type = "file";
	if (cf_content_type) {
		string content_type = CFStringToString(cf_content_type);
		if (content_type == "public.folder" || content_type == "public.directory") {
			file_type = "directory";
		} else if (content_type == "public.symlink") {
			file_type = "symlink";
		}
		CFRelease(cf_content_type);
	}

	// Get timestamps
	CFDateRef cf_modified = (CFDateRef)MDItemCopyAttribute(item, kMDItemContentModificationDate);
	CFDateRef cf_created = (CFDateRef)MDItemCopyAttribute(item, kMDItemContentCreationDate);
	CFDateRef cf_accessed = (CFDateRef)MDItemCopyAttribute(item, kMDItemLastUsedDate);

	// Column 0: path
	output.SetValue(0, row, Value(full_path));
	// Column 1: name
	output.SetValue(1, row, Value(file_name));
	// Column 2: extension
	output.SetValue(2, row, Value(extension));
	// Column 3: size
	output.SetValue(3, row, Value::BIGINT(file_size));
	// Column 4: file_type
	output.SetValue(4, row, Value(file_type));
	// Column 5: modified_at
	output.SetValue(5, row, CFDateToTimestamp(cf_modified));
	// Column 6: created_at
	output.SetValue(6, row, CFDateToTimestamp(cf_created));
	// Column 7: accessed_at
	output.SetValue(7, row, CFDateToTimestamp(cf_accessed));

	if (cf_modified) {
		CFRelease(cf_modified);
	}
	if (cf_created) {
		CFRelease(cf_created);
	}
	if (cf_accessed) {
		CFRelease(cf_accessed);
	}

	// Get permissions and owner from stat (Spotlight doesn't provide these directly)
	if (!full_path.empty()) {
		struct stat st;
		if (lstat(full_path.c_str(), &st) == 0) {
			output.SetValue(8, row, Value(ApfsModeToPermissionString(st.st_mode)));
			output.SetValue(9, row, Value(ApfsGetOwnerName(st.st_uid)));

			// Fix file_type from stat if spotlight didn't tell us
			if (S_ISDIR(st.st_mode)) {
				output.SetValue(4, row, Value("directory"));
			} else if (S_ISLNK(st.st_mode)) {
				output.SetValue(4, row, Value("symlink"));
			}
		} else {
			output.SetValue(8, row, Value());
			output.SetValue(9, row, Value());
		}
	} else {
		output.SetValue(8, row, Value());
		output.SetValue(9, row, Value());
	}

	// Column 10: depth
	output.SetValue(10, row, Value::INTEGER(ComputeDepth(full_path, root_path)));
}

// ============================================================
// apfs_scan spotlight mode
// ============================================================

ApfsSpotlightScanGlobalState::~ApfsSpotlightScanGlobalState() {
	if (query) {
		CFRelease(static_cast<MDQueryRef>(query));
		query = nullptr;
	}
}

unique_ptr<FunctionData> ApfsSpotlightScanBind(ClientContext &context, TableFunctionBindInput &input,
                                               vector<LogicalType> &return_types, vector<string> &names) {
	auto bind_data = make_uniq<ApfsSpotlightScanBindData>();
	bind_data->root_path = input.inputs[0].GetValue<string>();
	return std::move(bind_data);
}

unique_ptr<GlobalTableFunctionState> ApfsSpotlightScanInit(ClientContext &context, TableFunctionInitInput &input) {
	auto &bind_data = input.bind_data->Cast<ApfsSpotlightScanBindData>();
	auto state = make_uniq<ApfsSpotlightScanGlobalState>();

	string query_string;
	if (bind_data.has_since) {
		// Incremental scan: only files modified after 'since' timestamp
		// Convert microseconds since epoch to ISO date string
		double unix_seconds = static_cast<double>(bind_data.since_timestamp) / static_cast<double>(Interval::MICROS_PER_SEC);
		time_t t = static_cast<time_t>(unix_seconds);
		struct tm tm_val;
		gmtime_r(&t, &tm_val);
		char date_buf[64];
		snprintf(date_buf, sizeof(date_buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
		         tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
		         tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);

		query_string = string("kMDItemFSContentChangeDate >= $time.iso(") + date_buf + ")";
	} else {
		// Full scan: all files and directories
		query_string = "kMDItemFSName = \"*.*\" || kMDItemContentType = \"public.folder\"";
	}
	RunMDQuery(query_string, bind_data.root_path, state->query, state->total_count);

	return std::move(state);
}

void ApfsSpotlightScanFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	auto &state = data.global_state->Cast<ApfsSpotlightScanGlobalState>();
	auto &bind_data = data.bind_data->Cast<ApfsSpotlightScanBindData>();

	if (state.finished || state.current_index >= state.total_count) {
		state.finished = true;
		output.SetCardinality(0);
		return;
	}

	auto md_query = static_cast<MDQueryRef>(state.query);
	idx_t count = 0;

	while (count < STANDARD_VECTOR_SIZE && state.current_index < state.total_count) {
		MDItemRef item = (MDItemRef)MDQueryGetResultAtIndex(md_query, static_cast<CFIndex>(state.current_index));
		if (item) {
			FillRowFromMDItem(item, bind_data.root_path, output, count);
			count++;
		}
		state.current_index++;
	}

	if (state.current_index >= state.total_count) {
		state.finished = true;
	}

	output.SetCardinality(count);
}

// ============================================================
// apfs_search
// ============================================================

ApfsSearchGlobalState::~ApfsSearchGlobalState() {
	if (query) {
		CFRelease(static_cast<MDQueryRef>(query));
		query = nullptr;
	}
}

unique_ptr<FunctionData> ApfsSearchBind(ClientContext &context, TableFunctionBindInput &input,
                                        vector<LogicalType> &return_types, vector<string> &names) {
	auto bind_data = make_uniq<ApfsSearchBindData>();
	bind_data->keyword = input.inputs[0].GetValue<string>();
	return std::move(bind_data);
}

unique_ptr<GlobalTableFunctionState> ApfsSearchInit(ClientContext &context, TableFunctionInitInput &input) {
	auto &bind_data = input.bind_data->Cast<ApfsSearchBindData>();
	auto state = make_uniq<ApfsSearchGlobalState>();

	if (bind_data.keyword.empty()) {
		// Empty keyword: return no results
		state->finished = true;
		return std::move(state);
	}

	// Search by filename pattern: kMDItemFSName = "*keyword*"
	string query_string = "kMDItemFSName == '*" + bind_data.keyword + "*'cdw";
	RunMDQuery(query_string, "", state->query, state->total_count);

	return std::move(state);
}

void ApfsSearchFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	auto &state = data.global_state->Cast<ApfsSearchGlobalState>();

	if (state.finished || state.current_index >= state.total_count) {
		state.finished = true;
		output.SetCardinality(0);
		return;
	}

	auto md_query = static_cast<MDQueryRef>(state.query);
	idx_t count = 0;

	while (count < STANDARD_VECTOR_SIZE && state.current_index < state.total_count) {
		MDItemRef item = (MDItemRef)MDQueryGetResultAtIndex(md_query, static_cast<CFIndex>(state.current_index));
		if (item) {
			FillRowFromMDItem(item, "/", output, count);
			count++;
		}
		state.current_index++;
	}

	if (state.current_index >= state.total_count) {
		state.finished = true;
	}

	output.SetCardinality(count);
}

#else
// Non-Apple stubs

ApfsSpotlightScanGlobalState::~ApfsSpotlightScanGlobalState() {
}

ApfsSearchGlobalState::~ApfsSearchGlobalState() {
}

unique_ptr<FunctionData> ApfsSpotlightScanBind(ClientContext &context, TableFunctionBindInput &input,
                                               vector<LogicalType> &return_types, vector<string> &names) {
	throw InvalidInputException("apfs_scan spotlight mode is only available on macOS");
}

unique_ptr<GlobalTableFunctionState> ApfsSpotlightScanInit(ClientContext &context, TableFunctionInitInput &input) {
	throw InvalidInputException("apfs_scan spotlight mode is only available on macOS");
}

void ApfsSpotlightScanFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	throw InvalidInputException("apfs_scan spotlight mode is only available on macOS");
}

unique_ptr<FunctionData> ApfsSearchBind(ClientContext &context, TableFunctionBindInput &input,
                                        vector<LogicalType> &return_types, vector<string> &names) {
	throw InvalidInputException("apfs_search is only available on macOS");
}

unique_ptr<GlobalTableFunctionState> ApfsSearchInit(ClientContext &context, TableFunctionInitInput &input) {
	throw InvalidInputException("apfs_search is only available on macOS");
}

void ApfsSearchFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	throw InvalidInputException("apfs_search is only available on macOS");
}

#endif // __APPLE__

} // namespace duckdb
