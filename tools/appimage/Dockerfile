# The machine the released AppImage is built on: an old one, on purpose.
#
# An AppImage carries its libraries but not the C library, which must be at least
# as new as the one it was built with. Built on Ubuntu 26.04 it starts on nothing
# older (glibc 2.43); built here it asks for glibc 2.35, which Ubuntu 22.04,
# Debian 12 and everything since have.
#
# OpenCV and VTK are built here and not taken from the distribution. Debian's
# OpenCV reads pictures through GDAL, and GDAL brings Poppler and a database
# client, both GPL, into a package that never uses either. OpenCV builds its own
# TIFF reader for the same reason: Debian's brings JBIG-KIT, GPL as well.
FROM debian:12

RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential ca-certificates cmake file git ninja-build patchelf \
        qt6-base-dev qt6-base-dev-tools libqt6opengl6-dev libqt6svg6-dev \
        libgl-dev libglx-dev libegl-dev libx11-dev libxcursor-dev \
        libeigen3-dev \
        libjpeg-dev libpng-dev \
        libxcb-cursor0 xvfb xauth \
    && rm -rf /var/lib/apt/lists/*

ARG JOBS=12
RUN git clone -q --depth 1 --branch 4.10.0 https://github.com/opencv/opencv.git /src/opencv \
    && cmake -S /src/opencv -B /src/opencv-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/deps \
        -DBUILD_LIST=core,imgproc,imgcodecs,flann,features2d,calib3d,objdetect \
        -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF \
        -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF \
        -DWITH_GDAL=OFF -DBUILD_TIFF=ON -DWITH_OPENEXR=OFF -DWITH_FFMPEG=OFF -DWITH_GTK=OFF -DWITH_QT=OFF \
        -DWITH_IPP=OFF -DWITH_OPENCL=OFF -DWITH_ITT=OFF -DWITH_1394=OFF -DWITH_V4L=OFF \
        -DWITH_OPENMP=ON \
    && ninja -C /src/opencv-build -j $JOBS install \
    && rm -rf /src/opencv-build /src/opencv

RUN git clone -q --depth 1 --branch v9.5.2 https://github.com/Kitware/VTK.git /src/vtk \
    && cmake -S /src/vtk -B /src/vtk-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/opt/deps -DBUILD_SHARED_LIBS=ON \
        -DVTK_BUILD_TESTING=OFF -DVTK_BUILD_EXAMPLES=OFF -DVTK_WRAP_PYTHON=OFF \
        -DVTK_QT_VERSION=6 \
        -DVTK_GROUP_ENABLE_StandAlone=DONT_WANT -DVTK_GROUP_ENABLE_Rendering=DONT_WANT \
        $(for m in hdf5 zlib CommonCore CommonDataModel RenderingCore RenderingOpenGL2 InteractionStyle \
              FiltersCore FiltersSources ImagingCore RenderingAnnotation IOImage IOXML \
              GUISupportQt ChartsCore ViewsContext2D RenderingContextOpenGL2 RenderingFreeType; \
              do echo -DVTK_MODULE_ENABLE_VTK_$m=YES; done) \
    && ninja -C /src/vtk-build -j $JOBS install \
    && rm -rf /src/vtk-build /src/vtk

ENV CMAKE_PREFIX_PATH=/opt/deps LD_LIBRARY_PATH=/opt/deps/lib QMAKE=/usr/lib/qt6/bin/qmake6

# The packaging tools, named by release and checked, so that a rebuild next year
# gives the same package.
ADD --checksum=sha256:c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d \
    https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage \
    /usr/local/bin/linuxdeploy
ADD --checksum=sha256:15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724 \
    https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/1-alpha-20250213-1/linuxdeploy-plugin-qt-x86_64.AppImage \
    /usr/local/bin/linuxdeploy-plugin-qt
RUN chmod 0755 /usr/local/bin/linuxdeploy /usr/local/bin/linuxdeploy-plugin-qt
# They are AppImages themselves, and a container has no FUSE to mount them with.
ENV APPIMAGE_EXTRACT_AND_RUN=1

# For the library a graphics card is reached through (the engine's tools/fetch-wgpu-native.sh).
RUN apt-get update && apt-get install -y --no-install-recommends curl unzip && rm -rf /var/lib/apt/lists/*
