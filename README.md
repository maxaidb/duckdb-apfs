# APFS Scanner — DuckDB Extension

A macOS file system scanner extension for DuckDB. Search and analyze your entire file system using SQL.

## Features

- **`apfs_scan(path, mode)`** — Scan directories recursively, returning file metadata (path, name, size, type, timestamps, permissions — 11 columns)
- **`apfs_search(keyword)`** — Spotlight-based instant file name search across the entire disk
- **`apfs_has_changes(path, since)`** — Check if any files in a directory have been modified since a given timestamp
- **Dual-engine scanning** — Spotlight mode (instant, uses macOS index) + fts mode (precise, POSIX directory traversal)

## Building

```bash
git clone --recurse-submodules https://github.com/<your-username>/duckdb-apfs.git
cd duckdb-apfs
make
```

The main binaries are:
- `./build/release/duckdb` — DuckDB CLI with apfs extension pre-loaded
- `./build/release/extension/apfs/apfs.duckdb_extension` — Loadable extension file

## Usage

```sql
-- Instant file search via Spotlight index
SELECT * FROM apfs_search('report') LIMIT 20;

-- Scan a directory using POSIX fts traversal
SELECT * FROM apfs_scan('/Users/max/Documents', 'fts');

-- Scan using Spotlight index (faster)
SELECT * FROM apfs_scan('/', 'spotlight');

-- Store results for analysis
CREATE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight');

-- Analyze: top extensions by disk usage
SELECT extension, COUNT(*) as cnt, SUM(size)/1024/1024/1024 as gb
FROM files WHERE file_type = 'file'
GROUP BY extension ORDER BY gb DESC LIMIT 20;

-- Check for recent changes
SELECT apfs_has_changes('/Users/max/Documents', TIMESTAMP '2026-01-01');
```

## Return Columns

| Column | Type | Description |
|--------|------|-------------|
| path | VARCHAR | Full file path |
| name | VARCHAR | File name |
| extension | VARCHAR | File extension (without `.`) |
| size | BIGINT | File size in bytes |
| file_type | VARCHAR | `file` / `directory` / `symlink` / `other` |
| modified_at | TIMESTAMP | Last modified time |
| created_at | TIMESTAMP | Creation time |
| accessed_at | TIMESTAMP | Last accessed time |
| permissions | VARCHAR | Permission string (e.g., `rwxr-xr-x`) |
| owner | VARCHAR | Owner username |
| depth | INTEGER | Depth relative to scan root |

## Running Tests

```bash
make test
```

## Platform

macOS only — requires APFS/HFS+ file system and Spotlight service.

## License

MIT
