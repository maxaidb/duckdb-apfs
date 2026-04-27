#include "apfs_has_changes.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/types/timestamp.hpp"
#include "duckdb/common/vector_operations/vector_operations.hpp"

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <ctime>
#endif

namespace duckdb {

#ifdef __APPLE__

//! Convert unix timestamp (seconds) to ISO 8601 string for MDQuery
static string UnixSecondsToISO(double unix_seconds) {
	time_t t = static_cast<time_t>(unix_seconds);
	struct tm tm_val;
	gmtime_r(&t, &tm_val);
	char buf[64];
	snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
	         tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
	         tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec);
	return string(buf);
}

static void ApfsHasChangesFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	UnifiedVectorFormat path_format;
	UnifiedVectorFormat since_format;
	args.data[0].ToUnifiedFormat(args.size(), path_format);
	args.data[1].ToUnifiedFormat(args.size(), since_format);

	auto path_data = UnifiedVectorFormat::GetData<string_t>(path_format);
	auto since_data = UnifiedVectorFormat::GetData<timestamp_t>(since_format);
	auto result_data = FlatVector::GetDataMutable<bool>(result);
	auto &result_validity = FlatVector::Validity(result);

	for (idx_t i = 0; i < args.size(); i++) {
		auto path_idx = path_format.sel->get_index(i);
		auto since_idx = since_format.sel->get_index(i);

		if (!path_format.validity.RowIsValid(path_idx) || !since_format.validity.RowIsValid(since_idx)) {
			result_validity.SetInvalid(i);
			continue;
		}

		string path = path_data[path_idx].GetString();
		timestamp_t since_ts = since_data[since_idx];

		// Convert DuckDB timestamp (microseconds since epoch) to unix seconds
		double unix_seconds = static_cast<double>(since_ts.value) / static_cast<double>(Interval::MICROS_PER_SEC);
		string iso_date = UnixSecondsToISO(unix_seconds);

		// Build MDQuery: find any file modified after 'since' within 'path'
		string query_string = string("kMDItemFSContentChangeDate >= $time.iso(") + iso_date + ")";

		CFStringRef query_cf =
		    CFStringCreateWithCString(kCFAllocatorDefault, query_string.c_str(), kCFStringEncodingUTF8);

		if (!query_cf) {
			result_validity.SetInvalid(i);
			continue;
		}

		MDQueryRef md_query = MDQueryCreate(kCFAllocatorDefault, query_cf, nullptr, nullptr);
		CFRelease(query_cf);

		if (!md_query) {
			result_validity.SetInvalid(i);
			continue;
		}

		// Set search scope
		if (!path.empty() && path != "/") {
			CFStringRef scope_cf =
			    CFStringCreateWithCString(kCFAllocatorDefault, path.c_str(), kCFStringEncodingUTF8);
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

		// Set batch size to 1 — we only need to know if ANY result exists
		MDQueryBatchingParams params;
		params.first_max_num = 1;
		params.first_max_ms = 1000;
		params.progress_max_num = 0;
		params.progress_max_ms = 0;
		params.update_max_num = 0;
		params.update_max_ms = 0;
		MDQuerySetBatchingParameters(md_query, params);

		Boolean success = MDQueryExecute(md_query, kMDQuerySynchronous);
		if (!success) {
			CFRelease(md_query);
			result_validity.SetInvalid(i);
			continue;
		}

		CFIndex result_count = MDQueryGetResultCount(md_query);
		result_data[i] = (result_count > 0);
		CFRelease(md_query);
	}
}

#else

static void ApfsHasChangesFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	throw InvalidInputException("apfs_has_changes is only available on macOS");
}

#endif // __APPLE__

ScalarFunction CreateApfsHasChangesFunction() {
	ScalarFunction func("apfs_has_changes", {LogicalType::VARCHAR, LogicalType::TIMESTAMP}, LogicalType::BOOLEAN,
	                    ApfsHasChangesFunction);
	func.stability = FunctionStability::VOLATILE;
	return func;
}

} // namespace duckdb
