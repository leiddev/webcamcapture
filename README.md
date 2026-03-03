# Webcam Capture Program

## 功能
- 实时捕获摄像头图像
- 保存JPEG格式图片
- 跨平台支持（Windows/Linux）
- **不依赖OpenCV**
 
## 依赖
- CMake 3.10+
- C++14 及以上编译器
- 支持 VFW（Windows）或 V4L2（Linux）的摄像头驱动

本项目已在 `3rdparty/libjpeg-turbo/` 中集成 **libjpeg‑turbo** 源码，根目录的 `CMakeLists.txt` 通过 `ExternalProject_Add` 自动构建并安装，无需在系统中单独安装 libjpeg 或 libjpeg‑turbo。

## Windows 编译步骤
```bash
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A x64
cmake --build . --config Release
```

## Linux 编译步骤
```bash
sudo apt-get install cmake g++
mkdir build && cd build
cmake ..
make
```

## 使用方法
- `s` 键：保存当前帧为JPEG
- `q` 键：退出程序
- 程序会自动每30帧保存一次图片

## 输出文件
- 手动保存: snapshot_时间戳.jpg
- 自动保存: auto_capture_时间戳.jpg

## 架构设计
```
camera/
├── CMakeLists.txt
├── main.cpp
├── 3rdparty/
│   └── libjpeg-turbo/        # 内置 libjpeg-turbo 源码（由 CMake 自动构建）
├── include/
│   ├── webcam_interface.h   # 抽象接口
│   ├── webcam_factory.h     # 工厂类
│   ├── vfw_capture.h        # Windows VFW
│   ├── v4l2_capture.h       # Linux V4L2
│   └── jpeg_helper.h        # JPEG编码
└── src/
    ├── webcam_interface.cpp
    ├── webcam_factory.cpp
    ├── vfw_capture.cpp      # Windows VFW
    └── v4l2_capture.cpp     # Linux V4L2
```
