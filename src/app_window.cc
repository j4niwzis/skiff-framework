// SPDX-License-Identifier: AGPL-3.0-only
// skiff.app in a window: the program's tree, its model and its hooks, as the
// page and the canvas have them, shown by skiff.platform.window -- laid out
// and painted by skiff's scene, drawn with Skia, its input SDL's. The same
// tree as the page's: what the program says of its look is in the nodes'
// specs and themes, so a window and a page look alike.
//
// The program is
//
//   SKIFF_APP_WINDOW(myapp::page, myapp::Hooks)        // <skiff/app_window.h>
//
// and a build that has the window (SKIFF_FRAMEWORK_WINDOW) and the scene
// (SKIFF_FRAMEWORK_CANVAS) has it.
export module skiff.app.window;

import std;
// Exported: SKIFF_APP_WINDOW names skiff::app::App where the program
// imports only this module.
export import skiff.app;
import skiff.app.canvas;
import skiff.scene;
import skiff.bind;
import skiff.ui;
import skiff.platform.window;
import skiff.platform.events;

export namespace skiff::app::window {

// How frames are made, as a program's hooks say it (frames(model)): read by
// the window by these names (skiff.platform.window's frame_options).
struct Frames {
  bool partial_redraw = true;  // only what changed repainted
  bool vsync = true;           // shown in step with the screen
  bool show_fps = false;       // the frame counter in the corner
  bool flash_redraws = false;  // what each frame repainted, outlined
};

// What window::run is given: the scene the tree is mounted on, rooted where
// the routing begins with the program's model and sink (canvas::Root), and
// the paint it is drawn with. What the program's hooks say beyond its tree
// is passed on, each where the hooks have it, with the model:
//   frame(Model &, double seconds)      at every frame, before the views follow
//   wake_in(const Model &) -> double    how long until it wants a frame of its own, in ms
//                                       (0: a frame as soon as the screen takes one)
//   frames(const Model &) -> Frames     how frames are made
//   focus_changed(Model &, bool)        the window given the keyboard, or losing it
//   shown_changed(Model &, bool)        the window on screen, or off it
//   files_given(Model &, std::vector<std::string>, bool dropped)
//   closing(Model &)                    the window going away
//   backgrounded(Model &)               off to the background, or ending
//   raw_event(Model &, const SDL_Event &) -> bool   an event before the scene; true takes it
template <class A> struct Program {
  using SceneTree = skiff::app::canvas::SceneTreeOf<A>;
  using Model = typename A::Model;

  skiff::scene::Scene<SceneTree> scene{std::in_place, skiff::app::canvas::sceneTree<A>()};
  skiff::bind::Binding<Model> binding;
  skiff::scene::detail::PlainPaint paint;
  std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();

  Program() { binding.refresh(scene.root(), A::model()); }

  skiff::scene::Scene<SceneTree> &window() { return scene; }
  skiff::scene::detail::PlainPaint &painting() { return paint; }

  // What a handler asked for and the model's change, shown: right after
  // each event, and between them before a frame -- the hooks' frame first,
  // where they have one, so that the views follow what it moved.
  void after_event() { settle(); }
  void before_frame() {
    if constexpr (requires { A::hooks().frame(A::model(), 0.0); })
      A::hooks().frame(A::model(), std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    settle();
  }

  [[nodiscard]] double wake_in() const {
    if constexpr (requires { A::hooks().wake_in(std::as_const(A::model())); })
      return static_cast<double>(A::hooks().wake_in(std::as_const(A::model())));
    else
      return std::numeric_limits<double>::infinity();
  }
  [[nodiscard]] Frames frames() const {
    if constexpr (requires { A::hooks().frames(std::as_const(A::model())); }) {
      const auto said = A::hooks().frames(std::as_const(A::model()));
      return {.partial_redraw = said.partial_redraw, .vsync = said.vsync, .show_fps = said.show_fps, .flash_redraws = said.flash_redraws};
    } else {
      return {};
    }
  }
  void focus_changed(bool on) {
    if constexpr (requires { A::hooks().focus_changed(A::model(), on); }) {
      A::hooks().focus_changed(A::model(), on);
      settle();
    }
  }
  void shown_changed(bool on) {
    if constexpr (requires { A::hooks().shown_changed(A::model(), on); }) {
      A::hooks().shown_changed(A::model(), on);
      settle();
    }
  }
  void files_given(std::vector<std::string> paths, bool dropped) {
    if constexpr (requires { A::hooks().files_given(A::model(), std::move(paths), dropped); }) {
      A::hooks().files_given(A::model(), std::move(paths), dropped);
      settle();
    }
  }
  // An event as SDL brought it, before the scene: the hooks' raw_event(Model &,
  // event) -> bool, where they have one; true takes it.
  template <class Event> bool raw_event(const Event &event) {
    if constexpr (requires { { A::hooks().raw_event(A::model(), event) } -> std::convertible_to<bool>; }) {
      const bool took = A::hooks().raw_event(A::model(), event);
      if (took) settle();
      return took;
    } else {
      return false;
    }
  }
  void closing() {
    if constexpr (requires { A::hooks().closing(A::model()); })
      A::hooks().closing(A::model());
  }
  void backgrounded() {
    if constexpr (requires { A::hooks().backgrounded(A::model()); })
      A::hooks().backgrounded(A::model());
  }

 private:
  // What was pressed and kept by its path -- where nothing was carried --
  // and what was answered and kept, delivered; then the tree read again
  // from the model.
  void settle() {
    auto &work = skiff::scene::hostWork();
    auto &root = scene.root();
    for (const auto &way : std::exchange(work.pressed, {}))
      (void)skiff::bind::press(root, A::model(), way, &A::sink());
    for (const auto &one : std::exchange(work.answers, {}))
      (void)skiff::bind::answer(root, A::model(), one, &A::sink());
    binding.refresh(root, A::model());
  }
};

// The program, until its window is closed: begun as the page begins it (its
// theme, its model as it starts), titled by the hooks where they say.
template <class A> int run(int, char **) {
  A::begin();
  skiff::platform::window::options how;
  if constexpr (requires { std::string(A::hooks().title()); })
    how.title = std::string(A::hooks().title());
  if constexpr (requires { A::hooks().window_size(); }) {
    const auto [width, height] = A::hooks().window_size();
    how.width = width;
    how.height = height;
  }
  Program<A> program;
  const skiff::platform::events::kinds kinds;
  return skiff::platform::window::run(program, how, kinds);
}

}  // namespace skiff::app::window
