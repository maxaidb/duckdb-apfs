#include "apfs_fts_scanner.hpp"
#include "apfs_utils.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/types/timestamp.hpp"
#include "duckdb/common/vector_operations/vector_operations.hpp"

#ifdef __APPLE__
#include <fts.h>
#include <sys/stat.h>
#include <pwd.h>
#include <unistd.h>
#endif

#include <cstring>

namespace duckdb {

#ifdef __APPLE__

//! Get file type string from FTSENT info
static string GetFileType(unsigned short info) {
	switch (info) {
	case FTS_F:
		return "file";
	case FTS_D:
	case FTS_DP:
		return "directory";
	case FTS_SL:
	case FTS_SLNONE:
		return "symlink";
	default:
		return "other";
	}
}

//! Convert timespec to DuckDB timestamp
static Value TimespecToTimestamp(const struct timespec &ts) {
	// Convert seconds since epoch to microseconds
	int64_t micros = static_cast<int64_t>(ts.tv_sec) * Interval::MICROS_PER_SEC +
	                 static_cast<int64_t>(ts.tv_nsec) / 1000;
	return Value::TIMESTAMP(timestamp_t(micros));
}

ApfsFtsScanGlobalState::~ApfsFtsScanGlobalState() {
	if (fts_handle) {
		fts_close(static_cast<FTS *>(fts_handle));
		fts_handle = nullptr;
	}
}

unique_ptr<FunctionData> ApfsFtsScanBind(ClientContext &context, TableFunctionBindInput &input,
                                         vector<LogicalType> &return_types, vector<string> &names) {
	// Note: return_types and names are already set by the caller (ApfsScanBind in apfs_extension.cpp)
	auto bind_data = make_uniq<ApfsFtsScanBindData>();
	bind_data->root_path = input.inputs[0].GetValue<string>();
	return std::move(bind_data);
}

unique_ptr<GlobalTableFunctionState> ApfsFtsScanInit(ClientContext &context, TableFunctionInitInput &input) {
	auto &bind_data = input.bind_data->Cast<ApfsFtsScanBindData>();
	auto state = make_uniq<ApfsFtsScanGlobalState>();

	// Validate path exists
	struct stat path_stat;
	if (stat(bind_data.root_path.c_str(), &path_stat) != 0) {
		throw IOException("apfs_scan: path '%s' does not exist or is not accessible", bind_data.root_path);
	}

	// Prepare path array for fts_open (must be NULL-terminated)
	char *path_argv[2];
	path_argv[0] = const_cast<char *>(bind_data.root_path.c_str());
	path_argv[1] = nullptr;

	// FTS_LOGICAL: follow symlinks; FTS_NOCHDIR: don't change working directory
	FTS *fts = fts_open(path_argv, FTS_LOGICAL | FTS_NOCHDIR, nullptr);
	if (!fts) {
		throw IOException("apfs_scan: failed to open directory '%s': %s", bind_data.root_path, strerror(errno));
	}
	state->fts_handle = fts;
	return std::move(state);
}

void ApfsFtsScanFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	auto &state = data.global_state->Cast<ApfsFtsScanGlobalState>();

	if (state.finished) {
		output.SetCardinality(0);
		return;
	}

	auto fts = static_cast<FTS *>(state.fts_handle);
	idx_t count = 0;

	while (count < STANDARD_VECTOR_SIZE) {
		FTSENT *entry = fts_read(fts);
		if (!entry) {
			state.finished = true;
			break;
		}

		// Skip post-order directory visits to avoid duplicates
		if (entry->fts_info == FTS_DP) {
			continue;
		}

		// Skip error entries but don't stop scanning
		if (entry->fts_info == FTS_ERR || entry->fts_info == FTS_DNR || entry->fts_info == FTS_NS) {
			continue;
		}

		string full_path = SanitizeUtf8(string(entry->fts_path));
		string file_name = SanitizeUtf8(string(entry->fts_name));
		string extension = ApfsGetFileExtension(file_name);
		string file_type = GetFileType(entry->fts_info);

		// Column 0: path (VARCHAR)
		output.SetValue(0, count, Value(full_path));
		// Column 1: name (VARCHAR)
		output.SetValue(1, count, Value(file_name));
		// Column 2: extension (VARCHAR)
		output.SetValue(2, count, Value(extension));

		if (entry->fts_statp) {
			struct stat *st = entry->fts_statp;
			// Column 3: size (BIGINT)
			output.SetValue(3, count, Value::BIGINT(static_cast<int64_t>(st->st_size)));
			// Column 4: file_type (VARCHAR)
			output.SetValue(4, count, Value(file_type));
			// Column 5: modified_at (TIMESTAMP)
			output.SetValue(5, count, TimespecToTimestamp(st->st_mtimespec));
			// Column 6: created_at (TIMESTAMP)
			output.SetValue(6, count, TimespecToTimestamp(st->st_birthtimespec));
			// Column 7: accessed_at (TIMESTAMP)
			output.SetValue(7, count, TimespecToTimestamp(st->st_atimespec));
			// Column 8: permissions (VARCHAR)
			output.SetValue(8, count, Value(ApfsModeToPermissionString(st->st_mode)));
			// Column 9: owner (VARCHAR)
			output.SetValue(9, count, Value(ApfsGetOwnerName(st->st_uid)));
		} else {
			// No stat info available
			output.SetValue(3, count, Value::BIGINT(0));
			output.SetValue(4, count, Value(file_type));
			for (idx_t col = 5; col <= 9; col++) {
				output.SetValue(col, count, Value());
			}
		}

		// Column 10: depth (INTEGER) — fts_level 0 is the root dir itself,
		// so we subtract 1 to make direct children depth=0
		int32_t depth = static_cast<int32_t>(entry->fts_level);
		if (depth > 0) {
			depth--;
		}
		output.SetValue(10, count, Value::INTEGER(depth));

		count++;
	}

	output.SetCardinality(count);
}

#else
// Non-Apple stubs

ApfsFtsScanGlobalState::~ApfsFtsScanGlobalState() {
}

unique_ptr<FunctionData> ApfsFtsScanBind(ClientContext &context, TableFunctionBindInput &input,
                                         vector<LogicalType> &return_types, vector<string> &names) {
	throw InvalidInputException("apfs_scan fts mode is only available on macOS");
}

unique_ptr<GlobalTableFunctionState> ApfsFtsScanInit(ClientContext &context, TableFunctionInitInput &input) {
	throw InvalidInputException("apfs_scan fts mode is only available on macOS");
}

void ApfsFtsScanFunction(ClientContext &context, TableFunctionInput &data, DataChunk &output) {
	throw InvalidInputException("apfs_scan fts mode is only available on macOS");
}

#endif // __APPLE__

} // namespace duckdb
