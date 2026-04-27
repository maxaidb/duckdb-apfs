# APFS Scanner — 构建指南

## 1. 环境要求

| 依赖 | 最低版本 | 说明 |
|------|---------|------|
| macOS | 10.15+ | 需要 APFS 文件系统和 Spotlight 服务 |
| Xcode Command Line Tools | 12.0+ | 提供 C++ 编译器和 macOS SDK |
| CMake | 3.5+ | 构建系统 |
| Go | 1.21+ | Web UI 后端（可选） |
| DuckDB 源码 | main 分支 | 作为 git submodule 引入（out-of-tree 模式） |

### 安装前置依赖

```bash
# Xcode Command Line Tools
xcode-select --install

# CMake (通过 Homebrew)
brew install cmake

# Go (可选，用于 Web UI)
brew install go
```

## 2. 编译 DuckDB + APFS 扩展

### 2.1 获取源码

```bash
# 克隆仓库（包含 DuckDB 和 extension-ci-tools 子模块）
git clone --recurse-submodules https://github.com/<your-username>/duckdb-apfs.git
cd duckdb-apfs
```

项目使用 Out-of-tree 模式，扩展注册通过 `extension_config.cmake` 完成：

```cmake
# extension_config.cmake（已包含在仓库中，无需手动创建）
duckdb_extension_load(apfs
    SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}
    LOAD_TESTS
)
```

### 2.2 编译

```bash
cd duckdb-apfs

# Release 版本（推荐！搜索性能比 Debug 快 40-80 倍）
make

# Debug 版本（仅用于开发调试 C++ 扩展代码）
make debug

# 使用 Ninja 加速编译
GEN=ninja make
```

### 2.3 编译产物

| 版本 | DuckDB CLI | 大小 | 动态扩展文件 |
|------|-----------|------|------------|
| **Release（推荐）** | `build/release/duckdb` | ~42MB | `build/release/extension/apfs/apfs.duckdb_extension` |
| Debug | `build/debug/duckdb` | ~554MB | `build/debug/extension/apfs/apfs.duckdb_extension` |

> **重要**：Debug 版因为 `-O0` 无优化 + `D_ASSERT` 断言检查，搜索 248 万文件时 ILIKE 查询**慢 40-80 倍**（Debug 31s vs Release 0.5s）。**Web UI 服务必须使用 Release 版**。详见 [设计文档 § 9.2](design.md#92-debug-vs-release-构建性能差异)。

### 2.4 验证编译结果

```bash
# 启动 DuckDB CLI（扩展已静态链接，无需 LOAD）
./build/release/duckdb

# 在 DuckDB shell 中直接使用
SELECT * FROM apfs_search('test') LIMIT 5;

# 验证扩展已加载
SELECT * FROM duckdb_extensions() WHERE extension_name = 'apfs';
```

## 3. 插件构建原理

### 3.1 构建流程概览

```
make (或 make debug)
  │
  ▼
Makefile
  │── include extension-ci-tools/makefiles/duckdb_extension.Makefile
  │       │
  │       ▼
  │   cmake -S duckdb/ -B build/release/
  │       │
  │       ├── 读取 extension_config.cmake
  │       │       └── duckdb_extension_load(apfs SOURCE_DIR ...)  ← 注册 apfs 扩展
  │       │
  │       ├── 加载 CMakeLists.txt (根目录)
  │       │       ├── build_static_extension(apfs ...)  → apfs_extension.a
  │       │       ├── build_loadable_extension(apfs ...) → apfs.duckdb_extension
  │       │       └── target_link_libraries(CoreFoundation, CoreServices)  ← macOS only
  │       │
  │       ▼
  │   cmake --build build/release/
  │
  ▼
build/release/duckdb                                     ← CLI 二进制（内含 apfs 扩展）
build/release/extension/apfs/apfs.duckdb_extension       ← 可动态加载的扩展文件
```

### 3.2 扩展 CMakeLists.txt 详解

```cmake
# CMakeLists.txt (项目根目录)

set(EXTENSION_SOURCES
    src/apfs_extension.cpp          # 扩展入口 + 函数注册
    src/apfs_fts_scanner.cpp        # fts(3) 目录遍历引擎
    src/apfs_spotlight_scanner.cpp   # Spotlight MDQuery 引擎
    src/apfs_has_changes.cpp        # 变更检测标量函数
    src/apfs_utils.cpp)             # 工具函数（UTF-8、权限、扩展名）

# 构建静态库 → 链接进 duckdb CLI 二进制
build_static_extension(apfs ${EXTENSION_FILES})

# 构建动态库 → .duckdb_extension 文件，可通过 LOAD 加载
build_loadable_extension(apfs "-warnings" ${EXTENSION_FILES})

# macOS 专有框架链接（Spotlight API 依赖）
if(APPLE)
    find_library(CORE_FOUNDATION_LIB CoreFoundation)
    find_library(CORE_SERVICES_LIB CoreServices)
    target_link_libraries(apfs_extension ${CORE_FOUNDATION_LIB} ${CORE_SERVICES_LIB})
    target_link_libraries(apfs_loadable_extension ${CORE_FOUNDATION_LIB} ${CORE_SERVICES_LIB})
endif()
```

核心构建宏的作用：
- **`build_static_extension`**：创建静态库 `apfs_extension`（`.a`），链接到 `duckdb_static`，最终编入 CLI 二进制
- **`build_loadable_extension`**：创建共享库 `apfs_loadable_extension`（`.duckdb_extension`），可通过 `LOAD` 语句动态加载

### 3.3 静态链接 vs 动态加载

| 构建产物 | 目标名 | 类型 | 使用方式 |
|----------|--------|------|---------|
| `build/release/duckdb` | `apfs_extension` | 静态库链入 CLI | 直接调用 SQL 函数，无需 `LOAD` |
| `build/release/extension/apfs/apfs.duckdb_extension` | `apfs_loadable_extension` | 共享库 | `LOAD 'path/to/apfs.duckdb_extension'` |

### 3.4 C 入口点（动态加载必需）

```cpp
extern "C" {
DUCKDB_CPP_EXTENSION_ENTRY(apfs, loader) {
    duckdb::LoadInternal(loader);
}
}
```

宏展开为 `apfs_duckdb_cpp_init` 函数。动态加载时 DuckDB 通过 `dlsym` 查找此符号并调用。

## 4. 插件注册机制

### 4.1 Extension 类继承

每个 DuckDB 扩展必须继承 `Extension` 基类：

```cpp
class ApfsExtension : public Extension {
public:
    void Load(ExtensionLoader &loader) override;   // 加载时注册功能
    std::string Name() override;                    // 扩展名称
    std::string Version() const override;           // 版本号
};
```

### 4.2 TableFunction 注册

在 `Load` 方法中通过 `ExtensionLoader` 注册 SQL 函数：

```cpp
static void LoadInternal(ExtensionLoader &loader) {
    // apfs_scan: 两个重载，支持 since 命名参数
    TableFunctionSet scan_set("apfs_scan");
    TableFunction scan_one_arg("apfs_scan", {VARCHAR}, ...);
    scan_one_arg.named_parameters["since"] = LogicalType::TIMESTAMP;
    scan_set.AddFunction(scan_one_arg);
    TableFunction scan_two_args("apfs_scan", {VARCHAR, VARCHAR}, ...);
    scan_two_args.named_parameters["since"] = LogicalType::TIMESTAMP;
    scan_set.AddFunction(scan_two_args);
    loader.RegisterFunction(scan_set);

    // apfs_search: 关键词搜索
    TableFunction search_func("apfs_search", {VARCHAR}, ...);
    loader.RegisterFunction(search_func);

    // apfs_has_changes: 变更检测标量函数
    loader.RegisterFunction(CreateApfsHasChangesFunction());
}
```

### 4.3 TableFunction 三回调模式

每个 TableFunction 由三个回调组成（DuckDB 标准模式）：

| 回调 | 作用 | 调用时机 |
|------|------|---------|
| **Bind** | 解析参数，定义返回列 schema（11 列） | SQL 解析阶段，仅调用一次 |
| **Init** | 初始化扫描状态（fts_open / MDQueryCreate） | 执行开始前 |
| **Scan** | 批量填充 DataChunk（每次最多 2048 行） | 循环调用直到返回 0 行 |

### 4.4 扩展加载流程

```
用户执行 SELECT * FROM apfs_scan(...)
    │
    ├── 静态链接：DuckDB 启动时已注册 apfs_scan 函数，直接调用
    │
    └── 动态加载（LOAD 'apfs.duckdb_extension'）：
         ├── dlopen() 加载 .duckdb_extension 共享库
         ├── dlsym("apfs_duckdb_cpp_init") 查找入口函数
         ├── 版本校验 + 签名校验
         └── 调用入口函数 → 注册 apfs_scan/apfs_search/apfs_has_changes
```

## 5. 扩展分发方式

### 5.1 方式一：分发编译好的 DuckDB CLI（推荐）

最简单的方式，将编译好的 DuckDB 二进制直接发给使用者：

```bash
# 编译 Release 版
make

# 分发这个文件（约 42MB，已包含 apfs 扩展）
cp build/release/duckdb /target/path/

# 接收方直接使用
./duckdb -c "SELECT * FROM apfs_search('test') LIMIT 5;"
```

### 5.2 方式二：分发 .duckdb_extension 动态库

```bash
# 编译产物
ls build/release/extension/apfs/apfs.duckdb_extension

# 接收方加载（需要版本匹配的 DuckDB）
SET allow_unsigned_extensions = true;
LOAD '/path/to/apfs.duckdb_extension';
SELECT * FROM apfs_search('test') LIMIT 5;
```

**注意**：
- 扩展必须与 DuckDB 版本**严格匹配**
- 未签名扩展需要 `allow_unsigned_extensions=true`
- macOS 需要同架构（arm64/x86_64）

### 5.3 方式三：Web UI 一体化分发

> **注意**：Web UI 是独立项目，不包含在本扩展仓库中。

只需两个文件：

```bash
# 1. Go 编译的 Web UI 二进制（已嵌入前端 HTML）
# 从 Web UI 项目编译获取 apfs-scanner 二进制

# 2. 带 apfs 扩展的 DuckDB CLI
cp build/release/duckdb /target/

# 在目标机器启动
./apfs-scanner -duckdb ./duckdb -addr :8999
# 浏览器打开 http://localhost:8999
```

### 5.4 方式四：搭建私有扩展仓库

```sql
-- 配置自定义仓库
SET custom_extension_repository = 'http://your-server.com/extensions';
INSTALL apfs;
LOAD apfs;
```

URL 格式：`http://server/{duckdb_version}/{platform}/apfs.duckdb_extension.gz`

## 6. 加载方式

### 6.1 静态链接（默认）

编译时扩展已链接进 `duckdb` 二进制，启动后直接可用：

```sql
-- 不需要 LOAD，直接使用
SELECT * FROM apfs_scan('/Users/max');
```

### 6.2 动态加载

```sql
-- 需要允许未签名扩展
SET allow_unsigned_extensions = true;

-- 从文件加载
LOAD 'build/release/extension/apfs/apfs.duckdb_extension';

-- 验证
SELECT * FROM apfs_search('test') LIMIT 5;
```

### 6.3 通过 Go 服务使用

> **注意**：Web UI 是独立项目，不包含在本扩展仓库中。

Go 服务通过 `os/exec` 调用 DuckDB CLI 子进程执行查询，自动检测 apfs 扩展是否可用。

## 7. macOS 权限配置

### 7.1 Spotlight 模式（无需额外权限）

```sql
SELECT * FROM apfs_scan('/', 'spotlight');
SELECT * FROM apfs_search('keyword');
```

### 7.2 fts 模式（需要 Full Disk Access）

授权步骤：
1. **系统设置** → **隐私与安全性** → **完全磁盘访问权限**
2. 点击 `+`，添加终端应用（Terminal.app / iTerm2 等）
3. 重启终端生效

### 7.3 SIP

**无需关闭 SIP**。SIP 保护的系统目录对文件分析意义不大。

## 8. 运行测试

```bash
# 编译 debug 版本
make debug

# 运行全部 apfs 测试（8 个测试文件）
make test_debug

# 或直接运行
build/debug/test/unittest "test/sql/apfs/*"

# 运行单个测试
build/debug/test/unittest "test/sql/apfs/test_apfs_scan_fts.test"

# Release 版本测试
make test
```

## 9. 常见问题

### Q: Spotlight 搜不到某些文件？
Spotlight 仅索引已启用索引的卷宗。检查：`sudo mdutil -s /`。可切换到 `fts` 模式。

### Q: fts 模式扫描很慢？
全盘需 30-120 秒。建议缩小范围或优先使用 Spotlight 模式。

### Q: 编译时报 CoreFoundation 找不到？
运行 `xcode-select --install` 安装 Command Line Tools。

### Q: 如何只编译 apfs 扩展？
```bash
BUILD_EXTENSIONS="apfs" make debug
```

### Q: 动态扩展加载报版本不匹配？
`.duckdb_extension` 必须与 DuckDB 版本完全匹配。用同一份源码同时编译 DuckDB 和扩展。

### Q: 加载报 "unsigned extension"？
第三方扩展未经 DuckDB 官方签名，需要：`SET allow_unsigned_extensions = true;`

## 10. DuckDB 扩展开发参考

### 10.1 官方开发文档

| 资源 | 位置/URL | 说明 |
|------|---------|------|
| 扩展系统指南 | `extension/README.md` | DuckDB 仓库内，详解扩展类型和构建方式 |
| 扩展分发机制 | `extension/ExtensionDistribution.md` | INSTALL 命令的工作原理 |
| 扩展模板 | [github.com/duckdb/extension-template](https://github.com/duckdb/extension-template) | Out-of-tree 扩展开发起点 |
| C API 头文件生成 | `src/include/duckdb/main/capi/header_generation/README.md` | C API 扩展开发 |
| 测试框架 | `test/README.md` + `test/sqlite/README.md` | sqllogictest 格式说明 |

### 10.2 DuckDB 扩展开发规范

基于 DuckDB 源码和官方模板总结的扩展开发规范：

**文件组织**：
- 扩展入口：`<name>_extension.cpp` — Load/Name/Version + C 入口点
- 功能实现：每个 TableFunction 独立文件（如 `apfs_fts_scanner.cpp`）
- 头文件：`include/<name>_extension.hpp`
- 测试文件：`test/sql/<name>/test_<feature>.test`

**命名规范**（DuckDB C++ 约定）：
- 类/结构体：`CamelCase`（如 `ApfsExtension`）
- 函数名：`CamelCase`（如 `GetChunk`）
- 变量名：`lower_snake_case`（如 `file_path`）
- 常量：`UPPER_SNAKE_CASE`（如 `STANDARD_VECTOR_SIZE`）
- 命名空间：`duckdb`

**构建配置**：
- 使用 `build_static_extension` + `build_loadable_extension`
- macOS 框架通过 `find_library` + `target_link_libraries` 链接
- 版本号通过 `EXT_VERSION_<NAME>` 宏定义

**测试规范**（sqllogictest 格式）：
- 文件头必须包含 `# name:` / `# description:` / `# group:`
- 使用 `require <extension_name>` 声明依赖
- 使用 `require apple` 限定 macOS 平台
- `__TEST_DIR__` 提供测试临时目录
