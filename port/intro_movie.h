#pragma once

#include "texture.h"

#include <filesystem>
#include <memory>
#include <optional>

struct MovieFrame {
    Image image;
    double timestampMs;
};

class IntroMovie {
public:
    explicit IntroMovie(const std::filesystem::path& path);
    ~IntroMovie();
    uint32_t width() const;
    uint32_t height() const;
    double durationMs() const;
    std::optional<MovieFrame> next();
    // `silent`: the track plays as zeros (automated runs).
    void startAudio(bool silent = false);
    // OG-724: MyVideoView.VideoPause and VideoResume: the movie stands still and goes on from its position. The pictures
    // follow the audio position, or the caller's clock without audio.
    void pauseAudio();
    void resumeAudio();
    std::optional<double> audioPositionMs();
    void stopAudio();

private:
    struct Decoder;
    std::unique_ptr<Decoder> decoder;
};
