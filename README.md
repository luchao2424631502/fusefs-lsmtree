# funnyfuse

funnyfuse 是一个正在开发的用户态文件系统项目，目标是利用 RocksDB 的键值存储语义构建文件系统，探索文件系统操作与 RocksDB 数据操作之间的映射。

项目计划通过 FUSE 接收文件操作请求，使用 RocksDB 持久化文件系统的数据与元数据。目前面向 macOS，使用 C 语言和 RocksDB C API 开发，通过 macFUSE 提供 FUSE 3 接口。工程由 CMake 管理构建和 Workflow，RocksDB 依赖由 vcpkg 管理。

需要 CMake 3.25 或以上、Xcode Command Line Tools 和 `pkg-config`。从 [macFUSE 官网](https://macfuse.github.io/) 安装包含 FUSE 3 的版本后，运行 `pkg-config --modversion fuse3` 检查安装。

在项目根目录初始化 vcpkg。提交号与 `vcpkg.json` 的基线一致。

```sh
git init .vcpkg
git -C .vcpkg fetch --depth 1 https://github.com/microsoft/vcpkg.git a883d1219da1209e38c5bec577673ae309788a89
git -C .vcpkg checkout --detach FETCH_HEAD
./.vcpkg/bootstrap-vcpkg.sh -disableMetrics
```

运行 Workflow，完成配置、编译和测试。配置时 vcpkg 会安装 RocksDB。

```sh
cmake --workflow --preset macos
```

CTest 会调用 FUSE 3 的 `fuse_version()`，并使用 RocksDB 的 C API 在临时数据库中写入并读回一个键值。测试无需挂载文件系统。
