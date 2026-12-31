#import <AVFoundation/AVFoundation.h>

#include <thread>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "video.hpp"

namespace vxl::platform {
namespace {

constexpr double kBitsPerPixel = 0.25;

class AppleVideo final : public Video {
public:
    AppleVideo(const std::filesystem::path& path, const VideoFormat& format) : path_(path), partial_(path), format_(format) {
        partial_ += ".part";
        std::filesystem::remove(partial_);
        NSError* error = nil;
        writer_ = [AVAssetWriter assetWriterWithURL:[NSURL fileURLWithPath:@(partial_.c_str())] fileType:AVFileTypeMPEG4 error:&error];
        if (!writer_) fail(error);
        const double bits = kBitsPerPixel * format.width * format.height * format.images_per_second;
        input_ = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo
                                                    outputSettings:@{
                                                        AVVideoCodecKey : AVVideoCodecTypeH264,
                                                        AVVideoWidthKey : @(format.width),
                                                        AVVideoHeightKey : @(format.height),
                                                        AVVideoCompressionPropertiesKey : @{AVVideoAverageBitRateKey : @(bits), AVVideoProfileLevelKey : AVVideoProfileLevelH264HighAutoLevel},
                                                        AVVideoColorPropertiesKey : @{
                                                            AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
                                                            AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
                                                            AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2
                                                        }
                                                    }];
        input_.expectsMediaDataInRealTime = NO;
        images_ = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:input_
                                                                                   sourcePixelBufferAttributes:@{
                                                                                       (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
                                                                                       (id)kCVPixelBufferWidthKey : @(format.width),
                                                                                       (id)kCVPixelBufferHeightKey : @(format.height)
                                                                                   }];
        [writer_ addInput:input_];
        if (![writer_ startWriting]) fail(writer_.error);
        [writer_ startSessionAtSourceTime:kCMTimeZero];
    }

    ~AppleVideo() override {
        if (finished_) return;
        if (writer_.status == AVAssetWriterStatusWriting) [writer_ cancelWriting];
        std::error_code ignored;
        std::filesystem::remove(partial_, ignored);
    }

    void add(std::span<const std::byte> rgba) override {
        if (rgba.size() != static_cast<size_t>(format_.width) * static_cast<size_t>(format_.height) * 4) throw InvalidArgument("a video image has the wrong size");
        while (!input_.readyForMoreMediaData) {
            if (writer_.status != AVAssetWriterStatusWriting) fail(writer_.error);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CVPixelBufferRef image = nullptr;
        if (!images_.pixelBufferPool || CVPixelBufferPoolCreatePixelBuffer(nullptr, images_.pixelBufferPool, &image) != kCVReturnSuccess) fail(writer_.error);
        copy(rgba, image);
        const BOOL added = [images_ appendPixelBuffer:image withPresentationTime:CMTimeMake(count_, format_.images_per_second)];
        CVPixelBufferRelease(image);
        if (!added) fail(writer_.error);
        ++count_;
    }

    void finish() override {
        [input_ markAsFinished];
        [writer_ endSessionAtSourceTime:CMTimeMake(count_, format_.images_per_second)];
        const dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [writer_ finishWritingWithCompletionHandler:^{
            dispatch_semaphore_signal(done);
        }];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        if (writer_.status != AVAssetWriterStatusCompleted) fail(writer_.error);
        std::filesystem::rename(partial_, path_);
        finished_ = true;
    }

private:
    [[noreturn]] void fail(NSError* error) const {
        const char* reason = error.localizedDescription.UTF8String;
        throw FileError("cannot write the video " + to_utf8(path_.filename()) + ": " + (reason ? reason : "the encoder stopped"));
    }

    void copy(std::span<const std::byte> rgba, CVPixelBufferRef image) const {
        // The same as the video itself, so that the encoder leaves the colors alone.
        CVBufferSetAttachment(image, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(image, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
        CVPixelBufferLockBaseAddress(image, 0);
        auto* target = static_cast<std::byte*>(CVPixelBufferGetBaseAddress(image));
        const size_t stride = CVPixelBufferGetBytesPerRow(image), row = static_cast<size_t>(format_.width) * 4;
        for (size_t y = 0; y < static_cast<size_t>(format_.height); ++y)
            for (size_t x = 0; x < row; x += 4) {
                const std::byte* from = rgba.data() + y * row + x;
                std::byte* to = target + y * stride + x;
                to[0] = from[2];
                to[1] = from[1];
                to[2] = from[0];
                to[3] = std::byte{255};
            }
        CVPixelBufferUnlockBaseAddress(image, 0);
    }

    std::filesystem::path path_, partial_;
    VideoFormat format_;
    AVAssetWriter* writer_ = nil;
    AVAssetWriterInput* input_ = nil;
    AVAssetWriterInputPixelBufferAdaptor* images_ = nil;
    int64_t count_ = 0;
    bool finished_ = false;
};

}  // namespace

std::unique_ptr<Video> create_video(const std::filesystem::path& path, const VideoFormat& format) { return std::make_unique<AppleVideo>(path, format); }

}  // namespace vxl::platform
