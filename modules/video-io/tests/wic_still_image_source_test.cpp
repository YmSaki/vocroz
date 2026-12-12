// SPDX-License-Identifier: AGPL-3.0-only
//
// WIC による静止画のソースのテスト。画像はテストの中で WIC で書き、WARP のデバイスで読み込んで
// テクスチャの画素を確かめる。

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
#include <string>

#include <gtest/gtest.h>
#include <wincodec.h>
#include <windows.h>
#include <winrt/base.h>

#include "vocroz/video_io/factories.h"

#include "support/image_file_writer.h"
#include "support/texture_reader.h"
#include "win/d3d11_frame_handle.h"
#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {
namespace {

namespace fs = std::filesystem;
using test::Image;
using test::solid_image;
using test::write_image_file;
using video::VideoIoError;

class WicStillImageSourceTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
        ASSERT_TRUE(device);
        device_ = device.value();
        std::random_device random;
        folder_ = fs::temp_directory_path() / ("vocroz-video-io-" + std::to_string(random()));
        fs::create_directories(folder_ / "media");
    }

    void TearDown() override {
        std::error_code ignored;
        fs::remove_all(folder_, ignored);
    }

    fs::path media() const {
        return folder_ / "media";
    }

    std::optional<test::Pixels> pixels_of(const video::FrameRef& frame) {
        const auto& handle = dynamic_cast<const D3d11FrameHandle&>(*frame.handle);
        return test::read_pixels(*device_, handle.texture());
    }

    std::shared_ptr<GpuDevice> device_;
    fs::path folder_;
};

TEST_F(WicStillImageSourceTest, LoadsPngWithPremultipliedAlpha) {
    // 左は不透明の赤、右は半透明の緑。合成のため乗算済みアルファで読み込む。
    Image image{2, 1, {0, 0, 255, 255, 0, 255, 0, 128}};
    write_image_file(media() / "logo.png", GUID_ContainerFormatPng, {image});

    auto source = make_wic_still_image_source(device_, media(), "logo.png");
    ASSERT_TRUE(source);
    const auto frame = source.value()->latest_frame();
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->size, (video::Size{2, 1}));
    const auto pixels = pixels_of(*frame);
    ASSERT_TRUE(pixels);
    EXPECT_EQ(pixels->at(0, 0), (std::array<std::uint8_t, 4>{0, 0, 255, 255}));
    const auto translucent = pixels->at(1, 0);
    EXPECT_EQ(translucent[0], 0);
    EXPECT_NEAR(translucent[1], 128, 1);
    EXPECT_EQ(translucent[2], 0);
    EXPECT_EQ(translucent[3], 128);
}

TEST_F(WicStillImageSourceTest, ReturnsTheSameFrameEveryTime) {
    write_image_file(media() / "a.png", GUID_ContainerFormatPng, {solid_image(4, 4, 1, 2, 3)});
    auto source = make_wic_still_image_source(device_, media(), "a.png");
    ASSERT_TRUE(source);
    const auto first = source.value()->latest_frame();
    const auto second = source.value()->latest_frame();
    ASSERT_TRUE(first && second);
    EXPECT_EQ(first->handle, second->handle);
}

TEST_F(WicStillImageSourceTest, LoadsFirstFrameOfGif) {
    write_image_file(media() / "anim.gif", GUID_ContainerFormatGif,
                     {solid_image(3, 2, 0, 0, 255), solid_image(3, 2, 255, 0, 0)});
    auto source = make_wic_still_image_source(device_, media(), "anim.gif");
    ASSERT_TRUE(source);
    const auto frame = source.value()->latest_frame();
    ASSERT_TRUE(frame);
    EXPECT_EQ(frame->size, (video::Size{3, 2}));
    const auto pixels = pixels_of(*frame);
    ASSERT_TRUE(pixels);
    EXPECT_EQ(pixels->at(1, 1), (std::array<std::uint8_t, 4>{0, 0, 255, 255}));
}

TEST_F(WicStillImageSourceTest, LoadsJpegAndBmpInSubfolders) {
    fs::create_directories(media() / "Scene 1");
    write_image_file(media() / "Scene 1" / "photo.JPG", GUID_ContainerFormatJpeg,
                     {solid_image(16, 8, 0, 255, 0)});
    write_image_file(media() / "Scene 1" / "card.bmp", GUID_ContainerFormatBmp,
                     {solid_image(5, 7, 255, 255, 255)});

    auto jpeg = make_wic_still_image_source(device_, media(), "Scene 1/photo.JPG");
    ASSERT_TRUE(jpeg);
    EXPECT_EQ(jpeg.value()->latest_frame()->size, (video::Size{16, 8}));
    auto bmp = make_wic_still_image_source(device_, media(), "Scene 1/card.bmp");
    ASSERT_TRUE(bmp);
    EXPECT_EQ(bmp.value()->latest_frame()->size, (video::Size{5, 7}));
}

TEST_F(WicStillImageSourceTest, LoadsUtf8Names) {
    const std::u8string name = u8"背景.png";
    write_image_file(media() / fs::path(name), GUID_ContainerFormatPng,
                     {solid_image(2, 2, 0, 0, 0)});
    auto source =
        make_wic_still_image_source(device_, media(), std::string(name.begin(), name.end()));
    EXPECT_TRUE(source);
}

TEST_F(WicStillImageSourceTest, RejectsPathsOutsideTheMediaFolder) {
    // メディアフォルダの隣に置いた画像は、どの書き方でも開かない。
    write_image_file(folder_ / "secret.png", GUID_ContainerFormatPng, {solid_image(2, 2, 0, 0, 0)});
    write_image_file(media() / "ok.png", GUID_ContainerFormatPng, {solid_image(2, 2, 0, 0, 0)});
    const std::string absolute = (folder_ / "secret.png").string();
    for (const std::string& path :
         {std::string("../secret.png"), absolute, std::string("sub/../ok.png"),
          std::string("./ok.png"), std::string("..\\secret.png"), std::string("/ok.png"),
          std::string("C:ok.png"), std::string(""), std::string("sub//ok.png")}) {
        auto source = make_wic_still_image_source(device_, media(), path);
        ASSERT_FALSE(source) << path;
        EXPECT_EQ(source.error(), VideoIoError::kSourceUnavailable) << path;
    }
}

TEST_F(WicStillImageSourceTest, RejectsMissingFiles) {
    auto source = make_wic_still_image_source(device_, media(), "missing.png");
    ASSERT_FALSE(source);
    EXPECT_EQ(source.error(), VideoIoError::kSourceUnavailable);
}

TEST_F(WicStillImageSourceTest, RejectsOtherFormatsEvenWithAnImageExtension) {
    // 拡張子が対応外のファイルと、拡張子を偽った TIFF は開かない。
    write_image_file(media() / "image.tif", GUID_ContainerFormatTiff, {solid_image(2, 2, 0, 0, 0)});
    write_image_file(media() / "disguised.png", GUID_ContainerFormatTiff,
                     {solid_image(2, 2, 0, 0, 0)});
    for (const char* path : {"image.tif", "disguised.png"}) {
        auto source = make_wic_still_image_source(device_, media(), path);
        ASSERT_FALSE(source) << path;
        EXPECT_EQ(source.error(), VideoIoError::kSourceUnavailable) << path;
    }
}

TEST_F(WicStillImageSourceTest, AcceptsEdgesUpTo8192Pixels) {
    write_image_file(media() / "wide.png", GUID_ContainerFormatPng,
                     {solid_image(8192, 1, 0, 0, 0)});
    write_image_file(media() / "too-wide.png", GUID_ContainerFormatPng,
                     {solid_image(8193, 1, 0, 0, 0)});
    write_image_file(media() / "too-tall.png", GUID_ContainerFormatPng,
                     {solid_image(1, 8193, 0, 0, 0)});

    EXPECT_TRUE(make_wic_still_image_source(device_, media(), "wide.png"));
    for (const char* path : {"too-wide.png", "too-tall.png"}) {
        auto source = make_wic_still_image_source(device_, media(), path);
        ASSERT_FALSE(source) << path;
        EXPECT_EQ(source.error(), VideoIoError::kSourceUnavailable) << path;
    }
}

TEST_F(WicStillImageSourceTest, RejectsCorruptFiles) {
    {
        std::ofstream file(media() / "broken.png", std::ios::binary);
        file << "not an image";
    }
    auto source = make_wic_still_image_source(device_, media(), "broken.png");
    ASSERT_FALSE(source);
    EXPECT_EQ(source.error(), VideoIoError::kSourceUnavailable);
}

}  // namespace
}  // namespace vocroz::video_io
