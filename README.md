# ![](resources/images/ticket.ico) 云映12306客户端

*由Qt构建的 12306 GUI购票工具*

![](https://img.shields.io/badge/GPL-v3-blue.svg)
![](https://img.shields.io/badge/Qt-6.0.0-blue.svg)
![](https://img.shields.io/badge/C++-17-deeppink.svg)
![](https://img.shields.io/badge/12306-App-red.svg)

![](https://img.shields.io/badge/-Windows-blue?logo=windows)
![](https://img.shields.io/badge/-MacOS-black?logo=apple)
![](https://img.shields.io/badge/-Linux-333?logo=ubuntu)

### 支持功能
- **即时下单**
- **候补**
- **定时抢票**
- **捡漏**
- **学生票**
- **车次/席别优先规则**
- **选座**
- **自动打开支付页面**
- **持邮件通知**
- **Server酱通知**

### 测试平台
![](https://img.shields.io/badge/Windows-10-pass.svg) ![](https://img.shields.io/badge/MACOS-12.5.3-pass.svg) ![](https://img.shields.io/badge/Ubuntu-20.04-pass.svg)

### 软件截图
![](https://op9.top/img/running_snapshot.png)

**Qt版本要求**

``Qt 6.5 及以上``（CI 固定 Qt 6.6.2 + MSVC 2019；代码使用 Qt6 的 API，不再兼容 Qt5）

**操作系统要求**

``支持Windows/MacOS/Linux``

### 安装

##### 方法1 直接下载
2. 目前有两个网站用于发布已编译的安装包，其中Windows为便携版本，无需安装
   * [https://zezeez.github.io](https://zezeez.github.io)
   * [https://cdn1.lanzout.com/i2w4r2ts9y7a](https://cdn1.lanzout.com/i2w4r2ts9y7a)

从上述网站中下载安装包，优点是简单、开箱即用

##### 方法2 源代码编译
适合有代码基础的用户

#### 1. 安装Qt编译环境
编译器可选Virtual Studio或MinGW

#### 2. 导入项目
下载项目仓库代码，在QtCreator中`文件->打开文件或项目`打开项目中`yunying.pro`导入项目

#### 3. 构建并运行
点击左下角的绿色三角形即自动构建并运行，完成后会弹出软件登陆界面及主界面

顶层 `yunying.pro` 是 SUBDIRS 工程，会依次构建 corelib（纯逻辑静态库）、netlib（12306 协议与传输静态库）、app（主程序）与 tests。
命令行构建与测试：

```
# 本机验证过的组合：Qt 6.8.3 (mingw_64) + MinGW 13.1
# 一条命令：release 构建 + 8 个测试套件 + 4 个静态门禁
scripts/build.sh

# 或者手工：
qmake yunying.pro CONFIG+=release CONFIG-=debug_and_release && mingw32-make -j8
```

`scripts/build.sh` 默认使用 `C:/Qt/6.8.3/mingw_64` 与 `C:/Qt/Tools/mingw1310_64`，
可用 `QT_DIR` / `MINGW_DIR` 覆盖；`CONFIG=debug` 构建带 `Q_ASSERT` 的版本，
`SKIP_BUILD=1` 只跑门禁。脚本对任何编译告警也会失败——这份代码的基线是零告警。

CI（`.github/workflows/build.yml`）仍固定 Qt 6.6.2 + MSVC 2019，两套工具链都应保持可构建。

模块划分与依赖规则见 [ARCHITECTURE.md](docs/ARCHITECTURE.md)，可用 `python scripts/check_layers.py` 自查。

### 使用方法
如需了解操作步骤、使用方法，参照 [使用教程](https://op9.top/help.html) 提供的使用教程

## 声明
### 本软件仅用于学习交流，禁止用于任何商业行为，包括但不限于车票代购、倒卖、囤票、加价等行为，违者自行承担相关责任

## 许可证
### [GPL V3](LICENSE)
如果您自行发布了本软件、发布了本软件的修改版本或您的软件中包含了本软件的组件，请确保您的许可证是与`GPL V3`是相兼容的

