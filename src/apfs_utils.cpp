#include "apfs_utils.hpp"

namespace duckdb {

string SanitizeUtf8(const string &input) {
	string result;
	result.reserve(input.size());
	const auto *data = reinterpret_cast<const unsigned char *>(input.data());
	idx_t len = input.size();
	idx_t i = 0;

	while (i < len) {
		unsigned char c = data[i];
		if (c < 0x80) {
			// ASCII byte — always valid
			result.push_back(static_cast<char>(c));
			i++;
		} else if ((c & 0xE0) == 0xC0) {
			// 2-byte sequence
			if (i + 1 < len && (data[i + 1] & 0xC0) == 0x80) {
				// Check for overlong encoding (must encode >= U+0080)
				uint32_t cp = ((c & 0x1F) << 6) | (data[i + 1] & 0x3F);
				if (cp >= 0x80) {
					result.push_back(static_cast<char>(data[i]));
					result.push_back(static_cast<char>(data[i + 1]));
					i += 2;
				} else {
					// Overlong — replace
					result.append("\xEF\xBF\xBD"); // U+FFFD
					i++;
				}
			} else {
				result.append("\xEF\xBF\xBD");
				i++;
			}
		} else if ((c & 0xF0) == 0xE0) {
			// 3-byte sequence
			if (i + 2 < len && (data[i + 1] & 0xC0) == 0x80 && (data[i + 2] & 0xC0) == 0x80) {
				uint32_t cp = ((c & 0x0F) << 12) | ((data[i + 1] & 0x3F) << 6) | (data[i + 2] & 0x3F);
				if (cp >= 0x800 && (cp < 0xD800 || cp > 0xDFFF)) {
					result.push_back(static_cast<char>(data[i]));
					result.push_back(static_cast<char>(data[i + 1]));
					result.push_back(static_cast<char>(data[i + 2]));
					i += 3;
				} else {
					// Overlong or surrogate — replace
					result.append("\xEF\xBF\xBD");
					i++;
				}
			} else {
				result.append("\xEF\xBF\xBD");
				i++;
			}
		} else if ((c & 0xF8) == 0xF0) {
			// 4-byte sequence
			if (i + 3 < len && (data[i + 1] & 0xC0) == 0x80 && (data[i + 2] & 0xC0) == 0x80 &&
			    (data[i + 3] & 0xC0) == 0x80) {
				uint32_t cp = ((c & 0x07) << 18) | ((data[i + 1] & 0x3F) << 12) | ((data[i + 2] & 0x3F) << 6) |
				              (data[i + 3] & 0x3F);
				if (cp >= 0x10000 && cp <= 0x10FFFF) {
					result.push_back(static_cast<char>(data[i]));
					result.push_back(static_cast<char>(data[i + 1]));
					result.push_back(static_cast<char>(data[i + 2]));
					result.push_back(static_cast<char>(data[i + 3]));
					i += 4;
				} else {
					result.append("\xEF\xBF\xBD");
					i++;
				}
			} else {
				result.append("\xEF\xBF\xBD");
				i++;
			}
		} else {
			// Invalid leading byte — replace
			result.append("\xEF\xBF\xBD");
			i++;
		}
	}

	return result;
}

string ApfsGetFileExtension(const string &filename) {
	auto dot_pos = filename.rfind('.');
	if (dot_pos == string::npos || dot_pos == 0 || dot_pos == filename.size() - 1) {
		return "";
	}
	return filename.substr(dot_pos + 1);
}

#ifdef __APPLE__

string ApfsModeToPermissionString(mode_t mode) {
	string result;
	result.reserve(9);
	result += (mode & S_IRUSR) ? 'r' : '-';
	result += (mode & S_IWUSR) ? 'w' : '-';
	result += (mode & S_IXUSR) ? 'x' : '-';
	result += (mode & S_IRGRP) ? 'r' : '-';
	result += (mode & S_IWGRP) ? 'w' : '-';
	result += (mode & S_IXGRP) ? 'x' : '-';
	result += (mode & S_IROTH) ? 'r' : '-';
	result += (mode & S_IWOTH) ? 'w' : '-';
	result += (mode & S_IXOTH) ? 'x' : '-';
	return result;
}

string ApfsGetOwnerName(uid_t uid) {
	struct passwd *pw = getpwuid(uid);
	if (pw) {
		return string(pw->pw_name);
	}
	return std::to_string(uid);
}

#else

string ApfsModeToPermissionString(mode_t) {
	return "";
}

string ApfsGetOwnerName(uid_t) {
	return "";
}

#endif // __APPLE__

} // namespace duckdb
