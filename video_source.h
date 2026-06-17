#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

// VideoFile — feed a movie file into the engine as the External input,
// the same way the camera does. Decodes + loops the file via ffmpeg to
// raw rgb24 on a pipe; grab() returns one frame at a time.
//
// This is the "hit play" mechanism: point --video at a clip and it plays
// through the feedback engine on a loop. Mirrors the Camera interface so
// main.cpp treats both the same (fills camBuf → camTex).
//
// ffmpeg is already a runtime dependency (the MP4 recorder shells to it).
class VideoFile {
public:
    VideoFile() = default;
    ~VideoFile() { close(); }

    // Probe the file's native resolution + fps, then start a looping
    // ffmpeg decode to rgb24. Returns false if the file can't be read.
    bool open(const std::string& path) {
        if (!probe(path)) return false;
        // -stream_loop -1 → loop forever; -r paces output to the file fps so
        // playback runs at natural speed. rgb24 top-down matches camBuf.
        std::string ff = ffmpeg_bin();
        char cmd[2048];
        std::snprintf(cmd, sizeof cmd,
            "\"%s\" -hide_banner -loglevel error -nostdin "
            "-stream_loop -1 -re -i \"%s\" "
            "-f rawvideo -pix_fmt rgb24 -an -",
            ff.c_str(), path.c_str());
        pipe_ = popen(cmd, "r");
        if (!pipe_) return false;
        frame_.resize((size_t)w_ * h_ * 3);
        path_ = path;
        return true;
    }

    // Non-blocking-ish: reads exactly one frame from the pipe. Returns true
    // when a full frame was read into `rgb` (w*h*3). On short read (EOF /
    // pipe stall) returns false; caller keeps the previous frame.
    bool grab(uint8_t* rgb) {
        if (!pipe_) return false;
        size_t need = frame_.size(), got = 0;
        while (got < need) {
            size_t n = std::fread(frame_.data() + got, 1, need - got, pipe_);
            if (n == 0) return false;     // EOF / error; -stream_loop should prevent normal EOF
            got += n;
        }
        std::memcpy(rgb, frame_.data(), need);
        return true;
    }

    int  width()  const { return w_; }
    int  height() const { return h_; }
    bool active() const { return pipe_ != nullptr; }

    void close() {
        if (pipe_) { pclose(pipe_); pipe_ = nullptr; }
    }

private:
    FILE* pipe_ = nullptr;
    int   w_ = 0, h_ = 0;
    double fps_ = 24.0;
    std::string path_;
    std::vector<uint8_t> frame_;

    static std::string ffmpeg_bin() {
        // Prefer Homebrew ffmpeg; fall back to PATH.
        for (const char* p : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"})
            if (FILE* f = std::fopen(p, "r")) { std::fclose(f); return p; }
        return "ffmpeg";
    }
    static std::string ffprobe_bin() {
        for (const char* p : {"/opt/homebrew/bin/ffprobe", "/usr/local/bin/ffprobe"})
            if (FILE* f = std::fopen(p, "r")) { std::fclose(f); return p; }
        return "ffprobe";
    }

    bool probe(const std::string& path) {
        std::string pb = ffprobe_bin();
        char cmd[2048];
        std::snprintf(cmd, sizeof cmd,
            "\"%s\" -v error -select_streams v:0 "
            "-show_entries stream=width,height,r_frame_rate "
            "-of default=noprint_wrappers=1:nokey=0 \"%s\"",
            pb.c_str(), path.c_str());
        FILE* p = popen(cmd, "r");
        if (!p) return false;
        char line[256]; int w = 0, h = 0; double fps = 24.0;
        while (std::fgets(line, sizeof line, p)) {
            int v; char rate[64];
            if (std::sscanf(line, "width=%d", &v) == 1) w = v;
            else if (std::sscanf(line, "height=%d", &v) == 1) h = v;
            else if (std::sscanf(line, "r_frame_rate=%63s", rate) == 1) {
                int num = 0, den = 1;
                if (std::sscanf(rate, "%d/%d", &num, &den) == 2 && den) fps = (double)num / den;
            }
        }
        pclose(p);
        if (w <= 0 || h <= 0) return false;
        w_ = w; h_ = h; fps_ = fps;
        return true;
    }
};
