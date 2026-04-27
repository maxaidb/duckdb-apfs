# DuckDB APFS 扩展

用 SQL 查询你的 macOS 文件系统。本扩展为 DuckDB 提供类似 Windows Everything 的文件搜索和分析能力，底层基于 macOS Spotlight 索引和 POSIX `fts(3)` 目录遍历。

> **平台要求**：仅支持 macOS（需要 APFS/HFS+ 文件系统和 Spotlight 服务）

## 函数一览

### `apfs_scan(path [, mode] [, since=TIMESTAMP])`

递归扫描目录，以表的形式返回文件元数据（11 列）。

| 参数 | 类型 | 默认值 | 说明 |
|------|------|--------|------|
| `path` | VARCHAR | *（必填）* | 要扫描的目录路径 |
| `mode` | VARCHAR | `'fts'` | `'fts'`（POSIX 遍历，精确完整）或 `'spotlight'`（macOS 索引，极速） |
| `since` | TIMESTAMP | *（可选）* | 增量扫描——仅返回此时间戳之后修改的文件（仅 spotlight 模式） |

### `apfs_search(keyword)`

基于 Spotlight 索引的全盘文件名即时搜索。

| 参数 | 类型 | 说明 |
|------|------|------|
| `keyword` | VARCHAR | 文件名搜索关键词（大小写不敏感，支持通配符） |

### `apfs_has_changes(path, since)`

标量函数，检测指定目录内是否有文件在给定时间戳之后被修改。

| 参数 | 类型 | 说明 |
|------|------|------|
| `path` | VARCHAR | 目录路径 |
| `since` | TIMESTAMP | 检测此时间之后的变更 |
| **返回值** | BOOLEAN | 有变更返回 `true`，无变更返回 `false` |

## 返回列定义

三个函数共享相同的 11 列 schema：

| 列名 | 类型 | 说明 |
|------|------|------|
| `path` | VARCHAR | 完整文件路径 |
| `name` | VARCHAR | 文件名 |
| `extension` | VARCHAR | 扩展名（不含 `.`） |
| `size` | BIGINT | 文件大小（字节） |
| `file_type` | VARCHAR | `file` / `directory` / `symlink` / `other` |
| `modified_at` | TIMESTAMP | 最后修改时间 |
| `created_at` | TIMESTAMP | 创建时间 |
| `accessed_at` | TIMESTAMP | 最后访问时间 |
| `permissions` | VARCHAR | 权限字符串（如 `rwxr-xr-x`） |
| `owner` | VARCHAR | 文件所有者用户名 |
| `depth` | INTEGER | 相对于扫描根目录的深度 |

## 快速开始

```sql
-- 即时搜索（Spotlight，毫秒级）
SELECT * FROM apfs_search('report') LIMIT 20;

-- 扫描指定目录
SELECT * FROM apfs_scan('/Users/max/Documents', 'fts');

-- Spotlight 全盘扫描（秒级）
CREATE TABLE files AS SELECT * FROM apfs_scan('/', 'spotlight');

-- 各扩展名磁盘占用 TOP 20
SELECT extension, COUNT(*) AS cnt,
       SUM(size) / 1024 / 1024 / 1024 AS gb
FROM files
WHERE file_type = 'file'
GROUP BY extension
ORDER BY gb DESC
LIMIT 20;

-- 查找大于 1GB 的视频文件
SELECT name, path, size / 1024 / 1024 / 1024 AS gb
FROM files
WHERE extension IN ('mp4', 'mkv', 'avi', 'mov')
  AND size > 1024 * 1024 * 1024
ORDER BY size DESC;

-- 查找可能的重复文件（同名同大小）
SELECT name, size, COUNT(*) AS copies
FROM files
WHERE file_type = 'file'
GROUP BY name, size
HAVING copies > 1
ORDER BY size DESC;

-- 增量扫描：仅获取最近修改的文件
SELECT * FROM apfs_scan('/', 'spotlight',
    since=TIMESTAMP '2026-04-01 00:00:00');

-- 检测目录是否有变更
SELECT apfs_has_changes('/Users/max/Documents',
    TIMESTAMP '2026-04-01 00:00:00');
```

## 扫描模式对比

| 模式 | 引擎 | 速度 | 覆盖范围 | 权限要求 |
|------|------|------|---------|---------|
| `fts` | POSIX `fts(3)` | 全盘 30-120 秒 | 所有可访问文件 | 扫描受保护目录需要「完全磁盘访问权限」 |
| `spotlight` | macOS `MDQuery` | 全盘 1-3 秒 | 仅已索引文件 | 无需额外权限 |

**建议**：日常使用 `spotlight` 模式（快）。需要 100% 覆盖或扫描 `/tmp` 等未索引目录时用 `fts` 模式。

## 编译

### 前置依赖

- macOS 10.15+
- Xcode Command Line Tools（`xcode-select --install`）
- CMake 3.5+

### 从源码构建

```bash
git clone --recurse-submodules https://github.com/<your-username>/duckdb-apfs.git
cd duckdb-apfs

# Release 版本（推荐，性能比 Debug 快 40-80 倍）
make

# Debug 版本（用于开发调试）
make debug

# 使用 Ninja 加速编译
GEN=ninja make
```

### 构建产物

| 版本 | DuckDB CLI | 动态扩展文件 |
|------|-----------|-------------|
| Release | `build/release/duckdb` | `build/release/extension/apfs/apfs.duckdb_extension` |
| Debug | `build/debug/duckdb` | `build/debug/extension/apfs/apfs.duckdb_extension` |

CLI 二进制已静态链接扩展——直接运行 `./build/release/duckdb` 即可使用所有功能。

## 运行测试

```bash
# 运行全部 apfs 测试（8 个测试文件，74 个断言）
make test

# 或直接运行
build/debug/test/unittest "test/sql/apfs/*"

# 运行单个测试
build/debug/test/unittest "test/sql/apfs/test_apfs_scan_fts.test"
```

## 作为动态扩展加载

如果你已有独立安装的 DuckDB：

```sql
SET allow_unsigned_extensions = true;
LOAD '/path/to/apfs.duckdb_extension';
```

> 注意：扩展版本必须与 DuckDB 版本严格匹配。

## 项目结构

```
duckdb-apfs/
├── src/                          # C++ 扩展源码
│   ├── apfs_extension.cpp        # 入口，函数注册
│   ├── apfs_fts_scanner.cpp      # POSIX fts(3) 遍历引擎
│   ├── apfs_spotlight_scanner.cpp # Spotlight MDQuery 引擎 + apfs_search
│   ├── apfs_has_changes.cpp      # 变更检测标量函数
│   ├── apfs_utils.cpp            # 工具函数（UTF-8、权限、owner）
│   └── include/                  # 头文件
├── test/sql/apfs/                # 8 个 sqllogictest 测试文件
├── docs/                         # 设计文档、构建指南
├── duckdb/                       # DuckDB 源码（git submodule）
├── extension-ci-tools/           # CI 工具（git submodule）
├── CMakeLists.txt
├── Makefile
└── extension_config.cmake
```

## macOS 权限说明

| 函数 | 权限要求 |
|------|---------|
| `apfs_search()` | 无需额外权限 |
| `apfs_scan(path, 'spotlight')` | 无需额外权限 |
| `apfs_scan(path, 'fts')` | 扫描受保护目录需要「完全磁盘访问权限」 |
| `apfs_has_changes()` | 无需额外权限 |

授权步骤：**系统设置 → 隐私与安全性 → 完全磁盘访问权限 → 添加终端应用**。

## License

MIT
