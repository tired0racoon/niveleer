// SPDX-License-Identifier: MIT
// Kept apart from OpenCascade headers, which include a trimmed <windows.h>.
#include "video_writer.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#endif

namespace modeler::app {

#ifdef _WIN32

namespace {

template <class T>
void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

}  // namespace

struct VideoWriter::Impl {
    IMFSinkWriter* writer = nullptr;
    DWORD stream = 0;
    int width = 0, height = 0, fps = 30, frames = 0;
    bool started = false;
    QImage last;

    void write(const QImage& img) {
        const DWORD stride = static_cast<DWORD>(width * 4), size = stride * static_cast<DWORD>(height);
        IMFMediaBuffer* buffer = nullptr;
        IMFSample* sample = nullptr;
        BYTE* data = nullptr;
        if (SUCCEEDED(MFCreateMemoryBuffer(size, &buffer)) && SUCCEEDED(buffer->Lock(&data, nullptr, nullptr))) {
            MFCopyImage(data, static_cast<LONG>(stride), img.constBits(), static_cast<LONG>(img.bytesPerLine()), stride,
                        static_cast<DWORD>(height));
            buffer->Unlock();
            buffer->SetCurrentLength(size);
            if (SUCCEEDED(MFCreateSample(&sample))) {
                sample->AddBuffer(buffer);
                const LONGLONG duration = 10'000'000LL / fps;
                sample->SetSampleTime(frames * duration);
                sample->SetSampleDuration(duration);
                writer->WriteSample(stream, sample);
                ++frames;
            }
        }
        release(sample);
        release(buffer);
    }
};

VideoWriter::VideoWriter() : d(std::make_unique<Impl>()) {}
VideoWriter::~VideoWriter() { close(); }

bool VideoWriter::open(const QString& path, int width, int height, int fps) {
    close();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // already done by Qt in the GUI thread
    if (FAILED(MFStartup(MF_VERSION))) return false;
    d->started = true;
    d->width = width & ~1;
    d->height = height & ~1;
    d->fps = fps;
    d->frames = 0;

    IMFAttributes* attrs = nullptr;
    MFCreateAttributes(&attrs, 1);
    attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    HRESULT hr = MFCreateSinkWriterFromURL(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr, attrs, &d->writer);
    release(attrs);
    if (FAILED(hr)) return false;

    IMFMediaType* out = nullptr;
    IMFMediaType* in = nullptr;
    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, 3'000'000);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(out, MF_MT_FRAME_SIZE, static_cast<UINT32>(d->width), static_cast<UINT32>(d->height));
    MFSetAttributeRatio(out, MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
    MFSetAttributeRatio(out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    hr = d->writer->AddStream(out, &d->stream);

    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(d->width * 4));  // top-down rows
    MFSetAttributeSize(in, MF_MT_FRAME_SIZE, static_cast<UINT32>(d->width), static_cast<UINT32>(d->height));
    MFSetAttributeRatio(in, MF_MT_FRAME_RATE, static_cast<UINT32>(fps), 1);
    MFSetAttributeRatio(in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (SUCCEEDED(hr)) hr = d->writer->SetInputMediaType(d->stream, in, nullptr);
    if (SUCCEEDED(hr)) hr = d->writer->BeginWriting();
    release(out);
    release(in);
    if (FAILED(hr)) {
        release(d->writer);
        return false;
    }
    return true;
}

void VideoWriter::addFrame(const QImage& image) {
    if (!d->writer) return;
    QImage img = image.convertToFormat(QImage::Format_RGB32);
    if (img.width() != d->width || img.height() != d->height)
        img = img.scaled(d->width, d->height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    d->last = img;
    d->write(img);
}

void VideoWriter::repeatLastFrame(int count) {
    if (!d->writer || d->last.isNull()) return;
    for (int i = 0; i < count; ++i) d->write(d->last);
}

void VideoWriter::close() {
    if (d->writer) {
        d->writer->Finalize();
        release(d->writer);
    }
    if (d->started) {
        MFShutdown();
        d->started = false;
    }
}

bool VideoWriter::isOpen() const { return d->writer != nullptr; }
int VideoWriter::frameCount() const { return d->frames; }
int VideoWriter::fps() const { return d->fps; }

QImage VideoWriter::readFrame(const QString& path, int index) {
    QImage result;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(MFStartup(MF_VERSION))) return result;
    IMFAttributes* attrs = nullptr;
    MFCreateAttributes(&attrs, 1);
    attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    IMFSourceReader* reader = nullptr;
    if (SUCCEEDED(MFCreateSourceReaderFromURL(reinterpret_cast<LPCWSTR>(path.utf16()), attrs, &reader))) {
        IMFMediaType* type = nullptr;
        MFCreateMediaType(&type);
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, type);
        release(type);
        IMFMediaType* actual = nullptr;
        UINT32 w = 0, h = 0;
        LONG stride = 0;
        if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actual))) {
            MFGetAttributeSize(actual, MF_MT_FRAME_SIZE, &w, &h);
            UINT32 s = 0;
            stride = SUCCEEDED(actual->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)) ? static_cast<LONG>(s)
                                                                              : static_cast<LONG>(w * 4);
            release(actual);
        }
        for (int i = 0; i <= index; ++i) {
            DWORD flags = 0;
            IMFSample* sample = nullptr;
            if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags,
                                          nullptr, &sample)) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                release(sample);
                break;
            }
            if (sample && i == index) {
                IMFMediaBuffer* buffer = nullptr;
                if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer))) {
                    BYTE* data = nullptr;
                    DWORD len = 0;
                    if (SUCCEEDED(buffer->Lock(&data, nullptr, &len))) {
                        QImage img(static_cast<int>(w), static_cast<int>(h), QImage::Format_RGB32);
                        const LONG abs = stride < 0 ? -stride : stride;
                        for (UINT32 y = 0; y < h; ++y) {
                            const BYTE* row = stride >= 0 ? data + y * abs : data + (h - 1 - y) * abs;
                            memcpy(img.scanLine(static_cast<int>(y)), row, w * 4);
                        }
                        result = img;
                        buffer->Unlock();
                    }
                    release(buffer);
                }
            }
            release(sample);
        }
        release(reader);
    }
    release(attrs);
    MFShutdown();
    return result;
}

#else

struct VideoWriter::Impl {};
VideoWriter::VideoWriter() : d(std::make_unique<Impl>()) {}
VideoWriter::~VideoWriter() = default;
bool VideoWriter::open(const QString&, int, int, int) { return false; }
void VideoWriter::addFrame(const QImage&) {}
void VideoWriter::repeatLastFrame(int) {}
void VideoWriter::close() {}
bool VideoWriter::isOpen() const { return false; }
int VideoWriter::frameCount() const { return 0; }
int VideoWriter::fps() const { return 0; }
QImage VideoWriter::readFrame(const QString&, int) { return {}; }

#endif

}  // namespace modeler::app
