#pragma once

#include <future>
#include <optional>

#include "core/preview.hpp"
#include "ui_backend.hpp"

namespace vxl {

// Prepares a model for a game engine and shows it before it is saved. The work happens on another thread.
class GameWindow {
public:
    enum class Save { None, Glb, Obj };

    explicit GameWindow(gpu::Device& device) : device_(device) {}
    ~GameWindow() { stop_ = true; }
    GameWindow(const GameWindow&) = delete;
    GameWindow& operator=(const GameWindow&) = delete;
    void open(const Document& doc, int frame);
    bool is_open() const { return open_; }
    // Once per frame: starts the work that is due, and takes in what has finished.
    void keep_up();
    // What is in the window. Returns what the user wants to save.
    Save draw(UiBackend& ui);
    // True while the model does not match the settings yet.
    bool busy() const { return open_ && making_.valid(); }
    void forget_picture() { drawn_.reset(); }

    GameModel model() const { return with_pivot(made_->model, pivot_); }
    const GameTextures& textures() const { return made_->textures; }
    float voxel_size() const { return voxel_size_; }

private:
    struct Made {
        GameModel model;
        GameTextures textures;
    };
    struct Drawn {
        PreviewView view;
        int size = 0;
        friend bool operator==(const Drawn&, const Drawn&) = default;
    };

    void take_in();
    void picture(UiBackend& ui, float size);
    void settings();
    void results();

    gpu::Device& device_;
    bool open_ = false;
    Document doc_;
    int frame_ = 0;
    GameOptions options_;
    Pivot pivot_ = Pivot::Feet;
    float voxel_size_ = 0.1f;  // in meters
    StopFlag stop_{false};  // for what is being made
    std::future<Made> making_;
    std::optional<GameOptions> asked_;  // what is being made, or was made last
    std::optional<Made> made_;
    std::string problem_;
    PreviewView view_;
    std::optional<Drawn> drawn_;
    gpu::TexturePtr texture_;
};

}  // namespace vxl
