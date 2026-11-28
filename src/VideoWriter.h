// VideoWriter.h - writes MP4 (H.264) files with Windows Media Foundation.
// Built into Windows 10/11, so no ffmpeg is needed. (Windows "N" editions need the
// free Media Feature Pack from Microsoft.)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class VideoWriter {
public:
    ~VideoWriter() { close(); }
    // width/height are rounded down to even numbers (H.264 needs that).
    // quality: 0 standard, 1 high, 2 maximum (near lossless; bigger files, no gradient banding)
    static double bitrateFor(int width, int height, double fps, int quality);
    bool open(const std::string& utf8Path, int width, int height, double fps, std::string& error, int quality = 1);
    // rgba: width*height*4 bytes, top row first (the size given to open(), before rounding).
    bool writeFrame(const uint8_t* rgba, int srcWidth);
    bool close();
    bool isOpen() const { return m_writer != nullptr; }

private:
    void* m_writer = nullptr;   // IMFSinkWriter*
    unsigned long m_stream = 0;
    int m_w = 0, m_h = 0;
    long long m_frameDuration = 0, m_time = 0;
    int m_frame = 0;
    std::vector<uint8_t> m_nv12;
    bool m_comInit = false, m_mfInit = false;
};
