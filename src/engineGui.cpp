#include "engine.h"
#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include "engineGui.h"
#include "components/Bootable.h"
#include "components/BoundingSphere.h"
#include "components/Door.h"
#include "components/Key.h"
#include "components/Lock.h"
#include "components/Parent.h"
#include "components/RotateMovement.h"
#include "components/Scriptable.h"
#include "components/Light.h"
#include "components/TranslateMovement.h"
#include "MultiPlayer/Gui.h"
#include "glm/gtc/type_ptr.hpp"
#include "imgui/imgui.h"
#include "logger.h"
#include "persister.h"
#include "remote_app.h"
#include "string"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Config.h"
#include "time_utils.h"
#include "entity.h"
#include "systems/Boot.h"
#include "systems/Door.h"
#include "systems/Intersections.h"
#include "systems/KeyAndLock.h"
#include "systems/Scripts.h"
#include "systems/Update.h"
#include "tracy/Tracy.hpp"
#include "screen.h"
#include "time_utils.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <spdlog/spdlog.h>

EngineGui::EngineGui(Engine* engine,
                     shared_ptr<EntityRegistry> registry,
                     shared_ptr<LoggerVector> loggerVector)
  : engine(engine)
  , registry(registry)
  , loggerVector(loggerVector)
{
  // Setup Dear ImGui context
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |=
    ImGuiConfigFlags_NavEnableKeyboard; // Enable Keyboard Controls
  io.ConfigFlags |=
    ImGuiConfigFlags_NavEnableGamepad; // Enable Gamepad Controls

  static const char* kGlslVersion = "#version 100";
  ImGui_ImplOpenGL3_Init(kGlslVersion);
  io.DisplaySize = ImVec2(SCREEN_WIDTH, SCREEN_HEIGHT);
  io.BackendPlatformName = "hackmatrix-wlroots";
  io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;

  if (const char* flip = std::getenv("HACKMATRIX_IMGUI_FLIP")) {
    imguiFlipY = std::atoi(flip) != 0;
  }
  sceneSoakEnabled = std::getenv("HACKMATRIX_SCENE_SOAK") != nullptr;
  // Headless UI tests open the sidebar to reach the tabs; normal runs start
  // with it hidden behind the left-edge tab.
  if (std::getenv("HACKMATRIX_IMGUI_MULTIPLAYER_TAB") != nullptr ||
      std::getenv("HACKMATRIX_IMGUI_SYSTEM_TAB") != nullptr ||
      std::getenv("HACKMATRIX_IMGUI_KEY_CONTROL_TAB") != nullptr ||
      std::getenv("HACKMATRIX_IMGUI_MENU_OPEN") != nullptr) {
    menuVisible = true;
    menuAnim = 1.0f;
  }
}

void
EngineGui::render(double& fps, int frameIndex, vector<double>& frameTimes)
{
  ZoneScoped;
  static MultiPlayer::Gui gui(engine);
  GLint prevProgram = 0;
  GLint prevArray = 0;
  GLint prevTexture = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
  glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevArray);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTexture);
  if (!imguiGlInitialized) {
    imguiGlInitialized = true;
  }
  ImGui_ImplOpenGL3_NewFrame();
  ImGuiIO& io = ImGui::GetIO();
  // The GL backend does not know the framebuffer size; keep it in sync so the
  // overlay tracks output resizes.
  io.DisplaySize = ImVec2(SCREEN_WIDTH, SCREEN_HEIGHT);
  if (io.DeltaTime <= 0.0f) {
    io.DeltaTime = 1.0f / 60.0f;
  }
  ImGui::NewFrame();
  // Headless UI tests / screenshots can open the Scene Editor directly.
  static bool sceneEditorEnvChecked = false;
  if (!sceneEditorEnvChecked) {
    sceneEditorEnvChecked = true;
    if (std::getenv("HACKMATRIX_IMGUI_SCENE_EDITOR") != nullptr) {
      setSceneEditorOpen(true);
      // Select the first model so screenshots/tests exercise the Inspector
      // without synthetic mouse input.
      if (std::getenv("HACKMATRIX_IMGUI_SCENE_SELECT_FIRST") != nullptr) {
        for (auto [entity, persistable] :
             registry->view<Persistable>().each()) {
          if (registry->any_of<Model>(entity)) {
            sceneSelection = entity;
            break;
          }
        }
      }
      if (const char* selectedId =
            std::getenv("HACKMATRIX_IMGUI_SCENE_SELECT_ID")) {
        if (auto entity = registry->locateEntity(std::atoi(selectedId))) {
          sceneSelection = entity.value();
        }
      }
      if (const char* selectedIds =
            std::getenv("HACKMATRIX_IMGUI_SCENE_SELECT_IDS")) {
        sceneSelectionSet.clear();
        sceneSelection = entt::null;
        std::stringstream ids(selectedIds);
        std::string token;
        while (std::getline(ids, token, ',')) {
          if (auto entity = registry->locateEntity(std::atoi(token.c_str()))) {
            selectSceneEntity(entity.value(), true);
          }
        }
      }
      if (const char* gizmoMode =
            std::getenv("HACKMATRIX_IMGUI_SCENE_GIZMO")) {
        const std::string mode(gizmoMode);
        if (mode == "rotate") {
          sceneGizmoMode = SceneGizmoMode::Rotate;
        } else if (mode == "scale") {
          sceneGizmoMode = SceneGizmoMode::Scale;
        } else {
          sceneGizmoMode = SceneGizmoMode::Translate;
        }
      }
    }
  }
  // ImGui::ShowDemoWindow();
  // ImGui::SetNextWindowSize(ImVec2(120, 5));
  if (frameIndex == 0) {
    fps = 0;
    for (int i = 0; i < 20; i++) {
      fps = fps + frameTimes[i];
    }
    fps /= 20.0;
    if (fps > 0)
      fps = 1.0 / fps;
  }
  runSceneSoak();
  renderMenu(gui, fps);
  renderSceneEditor();

  renderChat();
  renderExitConfirm();
  renderSceneMismatchPrompt();

  // Free-look crosshair: the centre ray is what clicks and R aim with, so show
  // it whenever the cursor is grabbed and no window owns the input.
  if (auto* controls = engine->getControls()) {
    auto wm = engine->getWindowManager();
    if (controls->isCursorGrabbed() && wm &&
        !wm->hasCurrentOrPendingFocus()) {
      ImDrawList* draw = ImGui::GetForegroundDrawList();
      const float cx = io.DisplaySize.x * 0.5f;
      const float cy = io.DisplaySize.y * 0.5f;
      constexpr float gap = 4.0f;
      constexpr float arm = 7.0f;
      const auto cross = [&](ImU32 color, float thickness) {
        draw->AddLine(ImVec2(cx - gap - arm, cy),
                      ImVec2(cx - gap, cy),
                      color,
                      thickness);
        draw->AddLine(ImVec2(cx + gap, cy),
                      ImVec2(cx + gap + arm, cy),
                      color,
                      thickness);
        draw->AddLine(ImVec2(cx, cy - gap - arm),
                      ImVec2(cx, cy - gap),
                      color,
                      thickness);
        draw->AddLine(ImVec2(cx, cy + gap),
                      ImVec2(cx, cy + gap + arm),
                      color,
                      thickness);
      };
      // Amber crosshair when the centre ray is over a window edge/corner, so
      // free-view resize is discoverable.
      const unsigned edgeMask = controls->windowResizeHoverMask();
      const ImU32 fg = edgeMask != 0 ? IM_COL32(255, 190, 60, 235)
                                     : IM_COL32(255, 255, 255, 220);
      cross(IM_COL32(0, 0, 0, 180), 3.0f);
      cross(fg, 1.0f);
      draw->AddCircleFilled(ImVec2(cx, cy), 1.25f, fg);
      if (edgeMask != 0) {
        constexpr float s = 9.0f;
        draw->AddRect(ImVec2(cx - s, cy - s),
                      ImVec2(cx + s, cy + s),
                      fg,
                      0.0f,
                      0,
                      1.5f);
      }
    }
  }

  engine->setImguiWantsMouse(ImGui::GetIO().WantCaptureMouse);
  engine->renderImguiOverlays();
  ImGui::Render();

  ImDrawData* drawData = ImGui::GetDrawData();
  if (drawData) {
    if (imguiFlipY) {
      // Mirror vertices and clip rects so the overlay is not upside down in the
      // wlroots output FBO. Disable with HACKMATRIX_IMGUI_FLIP=0.
      const float fbHeight =
        drawData->DisplaySize.y * drawData->FramebufferScale.y;
      for (int n = 0; n < drawData->CmdListsCount; ++n) {
        ImDrawList* cmdList = drawData->CmdLists[n];
        for (int v = 0; v < cmdList->VtxBuffer.Size; ++v) {
          cmdList->VtxBuffer[v].pos.y = fbHeight - cmdList->VtxBuffer[v].pos.y;
        }
        for (int c = 0; c < cmdList->CmdBuffer.Size; ++c) {
          ImDrawCmd& cmd = cmdList->CmdBuffer[c];
          const float y0 = cmd.ClipRect.y;
          const float y1 = cmd.ClipRect.w;
          cmd.ClipRect.y = fbHeight - y1;
          cmd.ClipRect.w = fbHeight - y0;
        }
      }
    }
    ImGui_ImplOpenGL3_RenderDrawData(drawData);
  }

  // Restore GL bindings to minimize GL_INVALID_* spam on GLES2 drivers.
  glUseProgram(prevProgram);
  glBindBuffer(GL_ARRAY_BUFFER, prevArray);
  glBindTexture(GL_TEXTURE_2D, prevTexture);
}

void
EngineGui::renderMenu(MultiPlayer::Gui& gui, float fps)
{
  ImGuiViewport* viewport = ImGui::GetMainViewport();
  const float workW = viewport->WorkSize.x;
  const float workH = viewport->WorkSize.y;
  const float tabW = 26.0f;
  const float tabH = std::min(140.0f, workH * 0.25f);
  const float sideW = std::clamp(workW * 0.2f, 260.0f, workW * 0.4f);
  const float panelW = std::max(200.0f, sideW - tabW);
  const float margin = 8.0f;
  const float panelH = std::max(200.0f, workH - margin * 2.0f);

  const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
  const float target = menuVisible ? 1.0f : 0.0f;
  const float speed = 1.0f / 0.16f;
  if (menuAnim < target) {
    menuAnim = std::min(target, menuAnim + dt * speed);
  } else if (menuAnim > target) {
    menuAnim = std::max(target, menuAnim - dt * speed);
  }

  const bool drawPanel = menuAnim > 0.001f || menuVisible;
  if (drawPanel) {
    const float panelX = -panelW + menuAnim * (tabW + panelW);
    ImGui::SetNextWindowPos(
      ImVec2(viewport->WorkPos.x + panelX, viewport->WorkPos.y + margin),
      ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(panelW, panelH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 4.0f));
    ImGui::Begin("##hm_menu_panel",
                 nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoCollapse);
    ImGui::TextUnformatted("HackMatrix");
    ImGui::SameLine(ImGui::GetWindowWidth() - 38.0f);
    if (ImGui::SmallButton("<<")) {
      menuVisible = false;
    }
    ImGui::Separator();

    vector<string> debugMessages = loggerVector->fetch();
    if (ImGui::BeginTabBar("Developer Menu",
                           ImGuiTabBarFlags_FittingPolicyScroll)) {
      if (ImGui::BeginTabItem("FPS")) {
        ImGui::Text("%f fps", fps);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Debug Log")) {
        for (const auto& msg : debugMessages) {
          ImGui::TextWrapped("%s", msg.c_str());
        }
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Scene Editor")) {
        if (ImGui::Button("Open Scene Editor", ImVec2(-1.0f, 0.0f))) {
          setSceneEditorOpen(true);
        }
        ImGui::TextDisabled("Outliner + Inspector open as panels.");
        ImGui::TextDisabled("%zu entities", registry->storage<Persistable>().size());
        if (ImGui::Button("Persist All", ImVec2(-1.0f, 0.0f))) {
          registry->saveAll();
        }
        ImGui::EndTabItem();
      }
      const bool forceSystemTab =
        std::getenv("HACKMATRIX_IMGUI_SYSTEM_TAB") != nullptr;
      if (ImGui::BeginTabItem("System Config",
                              nullptr,
                              forceSystemTab ? ImGuiTabItemFlags_SetSelected
                                             : 0)) {
        renderSystemConfig();
        ImGui::EndTabItem();
      }
      const bool forceKeyControlTab =
        std::getenv("HACKMATRIX_IMGUI_KEY_CONTROL_TAB") != nullptr;
      if (ImGui::BeginTabItem("Key Control",
                              nullptr,
                              forceKeyControlTab ? ImGuiTabItemFlags_SetSelected
                                                 : 0)) {
        renderKeyControls();
        ImGui::EndTabItem();
      }
      const bool forceMultiplayerTab =
        std::getenv("HACKMATRIX_IMGUI_MULTIPLAYER_TAB") != nullptr;
      if (ImGui::BeginTabItem("Multiplayer",
                              nullptr,
                              forceMultiplayerTab ? ImGuiTabItemFlags_SetSelected
                                                  : 0)) {
        gui.Render();
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
  }

  // Edge tab: always visible, vertically centred on the left edge.
  ImGui::SetNextWindowPos(
    ImVec2(viewport->WorkPos.x, viewport->WorkPos.y + (workH - tabH) * 0.5f),
    ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(tabW, tabH), ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::Begin("##hm_menu_tab",
               nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground |
                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
  ImGui::InvisibleButton("##hm_menu_tab_btn", ImVec2(tabW, tabH));
  const bool hovered = ImGui::IsItemHovered();
  if (ImGui::IsItemClicked()) {
    menuVisible = !menuVisible;
  }
  ImDrawList* draw = ImGui::GetWindowDrawList();
  // Window draw lists take screen coordinates, not window-local ones.
  const ImVec2 p0 = ImGui::GetWindowPos();
  const ImVec2 p1(p0.x + tabW, p0.y + tabH);
  const ImU32 bg = hovered ? IM_COL32(60, 90, 140, 235)
                           : IM_COL32(32, 42, 58, 225);
  const ImU32 border = IM_COL32(110, 150, 200, 230);
  draw->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f),
                      ImVec2(p1.x, p1.y - 1.0f),
                      bg,
                      6.0f);
  draw->AddRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f),
                ImVec2(p1.x, p1.y - 1.0f),
                border,
                6.0f);
  const ImVec2 centre(p0.x + tabW * 0.5f, p0.y + tabH * 0.5f);
  constexpr float kArrow = 6.0f;
  const ImU32 fg = IM_COL32(230, 238, 248, 255);
  if (menuVisible) {
    draw->AddLine(ImVec2(centre.x + kArrow * 0.5f, centre.y - kArrow),
                  ImVec2(centre.x - kArrow * 0.5f, centre.y),
                  fg,
                  2.0f);
    draw->AddLine(ImVec2(centre.x - kArrow * 0.5f, centre.y),
                  ImVec2(centre.x + kArrow * 0.5f, centre.y + kArrow),
                  fg,
                  2.0f);
  } else {
    draw->AddLine(ImVec2(centre.x - kArrow * 0.5f, centre.y - kArrow),
                  ImVec2(centre.x + kArrow * 0.5f, centre.y),
                  fg,
                  2.0f);
    draw->AddLine(ImVec2(centre.x + kArrow * 0.5f, centre.y),
                  ImVec2(centre.x - kArrow * 0.5f, centre.y + kArrow),
                  fg,
                  2.0f);
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

void
EngineGui::renderKeyControls()
{
  auto config = Config::singleton();
  std::string modifierValue =
    config->get_or<std::string>("key_mappings.super_modifier", "super");
  std::string modifierLower = modifierValue;
  std::transform(modifierLower.begin(),
                 modifierLower.end(),
                 modifierLower.begin(),
                 [](unsigned char c) {
                   return static_cast<char>(std::tolower(c));
                 });
  const bool altModifier =
    !(modifierLower == "super" || modifierLower == "logo" ||
      modifierLower == "mod4" || modifierLower == "win");
  const std::string mod = altModifier ? "Alt" : "Super";

  const auto binding = [&](const char* action, const char* fallback) {
    std::string value = config->get_or<std::string>(
      std::string("key_mappings.") + action, fallback);
    if (!value.empty()) {
      value[0] = static_cast<char>(
        std::toupper(static_cast<unsigned char>(value[0])));
    }
    return value;
  };
  const auto section = [](const char* title) {
    ImGui::Spacing();
    ImGui::TextDisabled("%s", title);
    ImGui::Separator();
  };
  const auto beginTable = [](const char*) { return true; };
  const auto endTable = []() {};
  const auto row = [](const std::string& key, const char* action) {
    ImGui::TextColored(ImVec4(0.72f, 0.84f, 1.0f, 1.0f), "%s", key.c_str());
    ImGui::TextWrapped("%s", action);
    ImGui::Spacing();
  };

  ImGui::BeginChild("##key_controls_scroll", ImVec2(0.0f, 0.0f), false);
  ImGui::TextWrapped("Mod = %s", mod.c_str());
  ImGui::TextWrapped("Mod is key_mappings.super_modifier; use 'alt' for Alt.");
  ImGui::TextWrapped(
    "Focused app: plain keys go to app, Mod+ keys go to HackMatrix. Text "
    "fields consume game keys.");

  section("Configurable (config.yaml)");
  if (beginTable("##key_configurable")) {
    row(binding("move_forward", "w"), "Move forward (move_forward)");
    row(binding("move_back", "s"), "Move backward (move_back)");
    row(binding("move_left", "a"), "Move left (move_left)");
    row(binding("move_right", "d"), "Move right (move_right)");
    row(binding("toggle_cursor", "f"), "Show/hide cursor (toggle_cursor)");
    row(binding("screenshot", "p"), "Screenshot (screenshot)");
    row(binding("reload_config", "y"), "Reload config (reload_config)");
    row(binding("quit", "escape"), "Exit confirmation (quit)");
    row(mod + "+" + binding("unfocus_app", "e"),
        "Unfocus focused window (unfocus_app)");
    row(mod + "+" + binding("close_app", "q"),
        "Close focused window (close_app fallback)");
    row(binding("debug_mesh", ","), "Debug remesh (debug_mesh)");
    row(binding("select", "e"),
        "Select (select; currently a no-op)");
    row(modifierValue, "Modifier source (super_modifier)");
    endTable();
  }

  section("Window management");
  if (beginTable("##key_windows")) {
    row("R", "Focus window under crosshair/pointer");
    row("G (hold)", "Carry window in front of camera; release to commit");
    row("Left drag edge", "Resize window; opposite edge/corner stays anchored");
    row(mod + "+Arrow keys", "Move focused window in screen plane");
    row(mod + "+[ / ]", "Shrink / enlarge focused window");
    row(mod + "+- / =", "Shrink / enlarge focused window (alternative)");
    row(mod + "+1 .. " + mod + "+9", "Focus app hotkey slot 1..9");
    row("Shift+" + mod + "+1 .. 9",
        "Swap focused app into a hotkey slot");
    row(mod + "+Enter", "Launch terminal (no app focus)");
    endTable();
  }

  section("Desktop / launcher / exit");
  if (beginTable("##key_desktop")) {
    row("V", "Open launcher (wofi)");
    row("R", "Focus window under crosshair/pointer");
    row("T", "Open multiplayer chat (connected, no app focus)");
    row("Esc", "Exit confirmation when no app is focused");
    row("L", "Save world snapshot under saves/");
    row("Left click", "Deliver click to aimed window; otherwise place voxel");
    row("Right click", "Deliver click to aimed window; no world action");
    row("Wheel", "Scroll window under crosshair/pointer");
    endTable();
  }

  section("Chat / dialogs / remote control");
  if (beginTable("##key_dialogs")) {
    row("T", "Open chat (multiplayer connected)");
    row("Enter", "Send chat message / confirm exit dialog");
    row("Esc", "Close chat / cancel exit dialog");
    row("Esc", "Release remote window control");
    row("Other keys", "Forwarded to remote window while controlling");
    endTable();
  }

  section("Scene Editor");
  if (beginTable("##key_scene_editor")) {
    row("W A S D", "Move the editor camera");
    row("Mouse middle drag", "Look around in the editor viewport");
    row("Alt+W / Alt+E / Alt+R", "Move / Rotate / Scale gizmo mode");
    row("Drag X/Y/Z axis", "Move, rotate or scale selected entities");
    row("Ctrl+Left click", "Add/remove an entity from multi-selection");
    row("Delete", "Delete selected entities");
    row("Ctrl+D", "Duplicate selected entities");
    row("Ctrl+C / Ctrl+V", "Copy / paste selected entities");
    row("Shift while dragging", "Snap translation (0.25), rotation (15), scale (0.1)");
    row("Ctrl+Z", "Undo transform/structure edits");
    row("Ctrl+Shift+Z / Ctrl+Y", "Redo");
    row("Drag Outliner row", "Reparent entity");
    row("Right click Outliner row", "Unparent / focus in Inspector");
    row("Esc", "Close editor and discard edits since last Save");
    row("Ctrl+S", "Not bound; use the Save button");
    endTable();
  }

  section("Debug / legacy");
  if (beginTable("##key_debug")) {
    row("B", "Log block count");
    row("M", "Run mesh(false)");
    row(",", "Force remesh");
    row("/", "Toggle wireframe");
    row(".", "Open code for looked-at block");
    row("0", "Increase window animation duration");
    row("9", "Decrease window animation duration");
    row("= / +", "Increase camera speed by 0.05");
    row("- / _", "Decrease camera speed by 0.05");
    row("Shift+0", "Reset camera speed");
    row("Y", "Reload config (block-type debug shares this key)");
    row("E", "Vertical movement is currently a no-op (up/down both bound to E)");
    row("Delete", "Legacy path throws an error; do not press");
    endTable();
  }

  ImGui::EndChild();
}

void
EngineGui::renderSystemConfig()
{
  const double now = nowSeconds();
  auto slider = [](const char* label,
                   float* value,
                   float low,
                   float high,
                   const char* format) {
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::PushID(label);
    const bool changed = ImGui::SliderFloat("##value", value, low, high, format);
    ImGui::PopID();
    return changed;
  };
  auto persistFloat = [](const char* key, float value) {
    try {
      Config::singleton()->setFloatAndSave(key, value);
    } catch (...) {
      // Read-only config should not crash the UI.
    }
  };

  ImGui::TextUnformatted("Audio");
  ImGui::Separator();
  systemSettings_.refreshAudioIfDue(now);
  const AudioSettings& audio = systemSettings_.audio();
  if (!audio.available) {
    if (audio.backend.empty()) {
      ImGui::TextDisabled("No supported audio backend");
      ImGui::TextDisabled("(wpctl / pactl / amixer)");
    } else {
      ImGui::TextDisabled("%s: no server", audio.backend.c_str());
    }
  } else {
    static float volumeUi = 50.0f;
    if (!ImGui::IsAnyItemActive()) {
      volumeUi = audio.volume * 100.0f;
    }
    slider("Volume", &volumeUi, 0.0f, 100.0f, "%.0f%%");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      systemSettings_.setVolume(volumeUi / 100.0f);
    }
    bool muted = audio.muted;
    if (ImGui::Checkbox("Mute", &muted)) {
      systemSettings_.toggleMute();
    }
    ImGui::TextDisabled("Backend: %s", audio.backend.c_str());
  }

  ImGui::Separator();
  ImGui::TextUnformatted("Display");
  ImGui::Separator();
  systemSettings_.refreshBrightnessIfDue(now);
  const BrightnessSettings& brightness = systemSettings_.brightness();
  if (!brightness.available) {
    ImGui::TextDisabled("No backlight device");
  } else {
    static float brightnessUi = 50.0f;
    if (!ImGui::IsAnyItemActive()) {
      brightnessUi = brightness.max > 0
                       ? 100.0f * static_cast<float>(brightness.current) /
                           static_cast<float>(brightness.max)
                       : 0.0f;
    }
    ImGui::BeginDisabled(!brightness.writable);
    slider("Brightness", &brightnessUi, 0.0f, 100.0f, "%.0f%%");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      systemSettings_.setBrightness(brightnessUi / 100.0f);
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("Device: %s", brightness.device.c_str());
    if (!brightness.writable) {
      ImGui::TextDisabled("Read-only (permission denied)");
    }
  }

  ImGui::Separator();
  ImGui::TextUnformatted("HackMatrix");
  ImGui::Separator();
  Camera* camera = engine ? engine->getCamera() : nullptr;
  if (camera) {
    static float fovUi = 45.0f;
    if (!ImGui::IsAnyItemActive()) {
      fovUi = camera->getFovDegrees();
    }
    slider("FOV", &fovUi, 30.0f, 110.0f, "%.0f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      camera->setFovDegrees(fovUi);
      persistFloat("fov", fovUi);
    }

    static float farUi = 400.0f;
    if (!ImGui::IsAnyItemActive()) {
      farUi = camera->getFarPlane();
    }
    slider("Draw distance", &farUi, 20.0f, 1000.0f, "%.0f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      camera->setFarPlane(farUi);
      persistFloat("zFar", farUi);
    }

    static float sensitivityUi = 0.1f;
    if (!ImGui::IsAnyItemActive()) {
      sensitivityUi = camera->getLookSensitivity();
    }
    slider("Mouse sensitivity", &sensitivityUi, 0.01f, 0.5f, "%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      camera->setLookSensitivity(sensitivityUi);
      persistFloat("mouse_sensitivity", sensitivityUi);
    }

    static float speedUi = 0.03f;
    if (!ImGui::IsAnyItemActive()) {
      speedUi = camera->getCameraSpeed();
    }
    slider("Camera speed", &speedUi, 0.005f, 0.2f, "%.3f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      camera->setCameraSpeed(speedUi);
      persistFloat("camera_speed", speedUi);
    }
  }

  if (auto* controls = engine ? engine->getControls() : nullptr) {
    static float flopUi = 0.25f;
    if (!ImGui::IsAnyItemActive()) {
      flopUi = controls->getWindowFlop();
    }
    slider("Window animation (s)", &flopUi, 0.01f, 1.0f, "%.2f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      controls->setWindowFlop(flopUi);
      persistFloat("window_flop", flopUi);
    }
  }
}

namespace {

std::string
sceneLower(std::string value)
{
  std::transform(value.begin(),
                 value.end(),
                 value.begin(),
                 [](unsigned char c) {
                   return static_cast<char>(std::tolower(c));
                 });
  return value;
}

bool
sceneProjectToScreen(const glm::mat4& projection,
                     const glm::mat4& view,
                     const glm::vec3& world,
                     ImVec2& screen)
{
  const glm::vec4 clip = projection * view * glm::vec4(world, 1.0f);
  if (clip.w <= 1e-5f) {
    return false;
  }
  const float ndcX = clip.x / clip.w;
  const float ndcY = clip.y / clip.w;
  // createMouseRay() flips pointer NDC when the wlroots projection does.
  const float pointerNdcY = projection[1][1] < 0.0f ? -ndcY : ndcY;
  screen.x = (ndcX * 0.5f + 0.5f) * SCREEN_WIDTH;
  screen.y = (1.0f - (pointerNdcY * 0.5f + 0.5f)) * SCREEN_HEIGHT;
  return true;
}

float
sceneDistanceToSegment(const ImVec2& point,
                       const ImVec2& start,
                       const ImVec2& end)
{
  const float dx = end.x - start.x;
  const float dy = end.y - start.y;
  const float lengthSq = dx * dx + dy * dy;
  if (lengthSq < 1e-6f) {
    return std::hypot(point.x - start.x, point.y - start.y);
  }
  float t = ((point.x - start.x) * dx + (point.y - start.y) * dy) / lengthSq;
  t = std::clamp(t, 0.0f, 1.0f);
  const float nearestX = start.x + t * dx;
  const float nearestY = start.y + t * dy;
  return std::hypot(point.x - nearestX, point.y - nearestY);
}

const glm::vec3 kGizmoAxes[3] = { glm::vec3(1.0f, 0.0f, 0.0f),
                                  glm::vec3(0.0f, 1.0f, 0.0f),
                                  glm::vec3(0.0f, 0.0f, 1.0f) };
const ImU32 kGizmoColors[3] = { IM_COL32(235, 90, 90, 255),
                                IM_COL32(100, 215, 100, 255),
                                IM_COL32(100, 150, 255, 255) };
const char* const kGizmoNames[3] = { "X", "Y", "Z" };
const glm::vec3 kGizmoCircleA[3] = { glm::vec3(0.0f, 1.0f, 0.0f),
                                    glm::vec3(0.0f, 0.0f, 1.0f),
                                    glm::vec3(1.0f, 0.0f, 0.0f) };
const glm::vec3 kGizmoCircleB[3] = { glm::vec3(0.0f, 0.0f, 1.0f),
                                    glm::vec3(1.0f, 0.0f, 0.0f),
                                    glm::vec3(0.0f, 1.0f, 0.0f) };
constexpr float kGizmoPi = 3.14159265358979323846f;

std::string
sceneEntityLabel(const std::shared_ptr<EntityRegistry>& registry,
                 entt::entity entity)
{
  if (auto* bootable = registry->try_get<Bootable>(entity)) {
    std::string name = "Application";
    if (bootable->name.has_value() && !bootable->name->empty()) {
      name = bootable->name.value();
    } else if (!bootable->cmd.empty()) {
      const std::string commandName =
        std::filesystem::path(bootable->cmd).filename().string();
      if (!commandName.empty()) {
        name = commandName;
      }
    }
    // These are persisted app definitions, not necessarily running processes.
    return name + (bootable->pid.has_value() ? " (running)"
                                             : " (not running)");
  }
  if (auto* model = registry->try_get<Model>(entity)) {
    if (!model->path.empty()) {
      const std::string name =
        std::filesystem::path(model->path).filename().string();
      if (!name.empty()) {
        return name;
      }
    }
    return "Model";
  }
  if (registry->any_of<Light>(entity)) {
    return "Light";
  }
  if (registry->any_of<Scriptable>(entity)) {
    return "Script";
  }
  if (registry->any_of<Positionable>(entity)) {
    return "Empty Entity";
  }
  return "Entity";
}

std::string
sceneEntityTypeTag(const std::shared_ptr<EntityRegistry>& registry,
                   entt::entity entity)
{
  if (registry->any_of<Bootable>(entity)) {
    return "app";
  }
  if (registry->any_of<Model>(entity)) {
    return "model";
  }
  if (registry->any_of<Light>(entity)) {
    return "light";
  }
  if (registry->any_of<Scriptable>(entity)) {
    return "script";
  }
  return "entity";
}

bool
sceneEntityMatches(const std::shared_ptr<EntityRegistry>& registry,
                   entt::entity entity,
                   int64_t entityId,
                   const std::string& filterLower)
{
  if (filterLower.empty()) {
    return true;
  }

  std::string haystack = sceneEntityLabel(registry, entity) + " " +
                         sceneEntityTypeTag(registry, entity) + " " +
                         std::to_string(entityId);
  if (auto* model = registry->try_get<Model>(entity)) {
    haystack += " " + model->path + " model mesh";
  }
  if (auto* bootable = registry->try_get<Bootable>(entity)) {
    haystack += " " + bootable->cmd + " " + bootable->args + " app bootable";
  }
  if (registry->any_of<Positionable>(entity)) {
    haystack += " transform positionable";
  }
  if (registry->any_of<Light>(entity)) {
    haystack += " light";
  }
  if (registry->any_of<Door>(entity)) {
    haystack += " door";
  }
  if (registry->any_of<Key>(entity)) {
    haystack += " key";
  }
  if (registry->any_of<Lock>(entity)) {
    haystack += " lock";
  }
  if (registry->any_of<Parent>(entity)) {
    haystack += " parent";
  }
  if (registry->any_of<RotateMovement>(entity)) {
    haystack += " rotate rotate-movement";
  }
  if (registry->any_of<TranslateMovement>(entity)) {
    haystack += " translate translation";
  }
  if (registry->any_of<Scriptable>(entity)) {
    haystack += " script scriptable";
  }
  return sceneLower(std::move(haystack)).find(filterLower) !=
         std::string::npos;
}

entt::entity
sceneParentEntity(const std::shared_ptr<EntityRegistry>& registry,
                  entt::entity child)
{
  if (child == entt::null || !registry->valid(child)) {
    return entt::null;
  }
  auto* persistable = registry->try_get<Persistable>(child);
  if (!persistable) {
    return entt::null;
  }
  for (auto [entity, parent] : registry->view<Parent>().each()) {
    if (std::find(parent.childrenIds.begin(),
                  parent.childrenIds.end(),
                  static_cast<int>(persistable->entityId)) !=
        parent.childrenIds.end()) {
      return entity;
    }
  }
  return entt::null;
}

void
sceneRemoveChildFromAllParents(const std::shared_ptr<EntityRegistry>& registry,
                               int64_t childId)
{
  for (auto [entity, parent] : registry->view<Parent>().each()) {
    parent.childrenIds.erase(
      std::remove(parent.childrenIds.begin(),
                  parent.childrenIds.end(),
                  static_cast<int>(childId)),
      parent.childrenIds.end());
  }
}

void
sceneCollectDescendantIds(const std::shared_ptr<EntityRegistry>& registry,
                          entt::entity entity,
                          std::unordered_set<int64_t>& ids)
{
  auto* parent = registry->try_get<Parent>(entity);
  if (!parent) {
    return;
  }
  for (const int childId : parent->childrenIds) {
    if (!ids.insert(static_cast<int64_t>(childId)).second) {
      continue;
    }
    if (auto child = registry->locateEntity(childId)) {
      sceneCollectDescendantIds(registry, child.value(), ids);
    }
  }
}

void
scenePropagateParentTransform(const std::shared_ptr<EntityRegistry>& registry,
                              entt::entity parent,
                              const glm::vec3& oldPosition,
                              const glm::vec3& oldRotation,
                              float oldScale)
{
  auto* parentPositionable = registry->try_get<Positionable>(parent);
  auto* parentLinks = registry->try_get<Parent>(parent);
  if (!parentPositionable || !parentLinks || parentLinks->childrenIds.empty()) {
    return;
  }

  const glm::quat oldQuat = glm::quat(glm::radians(oldRotation));
  const glm::quat newQuat = glm::quat(glm::radians(parentPositionable->rotate));
  const glm::quat deltaQuat = newQuat * glm::inverse(oldQuat);
  const float scaleFactor =
    std::abs(oldScale) > 1e-6f ? parentPositionable->scale / oldScale : 1.0f;

  std::unordered_set<int64_t> descendantIds;
  sceneCollectDescendantIds(registry, parent, descendantIds);
  for (const int64_t id : descendantIds) {
    auto entity = registry->locateEntity(static_cast<int>(id));
    if (!entity.has_value()) {
      continue;
    }
    auto* child = registry->try_get<Positionable>(entity.value());
    if (!child) {
      continue;
    }
    child->pos = parentPositionable->pos +
                 deltaQuat * (child->pos - oldPosition) * scaleFactor;
    child->rotate = glm::degrees(glm::eulerAngles(
      deltaQuat * glm::quat(glm::radians(child->rotate))));
    child->scale =
      std::clamp(child->scale * scaleFactor, 0.01f, 1000.0f);
    child->damage();
  }
}

bool
sceneIsDescendantOf(const std::shared_ptr<EntityRegistry>& registry,
                    entt::entity candidate,
                    entt::entity ancestor)
{
  if (candidate == entt::null || ancestor == entt::null) {
    return false;
  }
  auto* ancestorPersistable = registry->try_get<Persistable>(ancestor);
  auto* candidatePersistable = registry->try_get<Persistable>(candidate);
  if (!ancestorPersistable || !candidatePersistable) {
    return false;
  }
  std::unordered_set<int64_t> descendants;
  sceneCollectDescendantIds(registry, ancestor, descendants);
  return descendants.contains(candidatePersistable->entityId);
}

struct SceneTransformState
{
  entt::entity entity = entt::null;
  glm::vec3 position{ 0.0f };
  glm::vec3 rotate{ 0.0f };
  float scale = 1.0f;
};

void
sceneApplyTransformStates(const std::shared_ptr<EntityRegistry>& registry,
                          const std::vector<SceneTransformState>& states)
{
  for (const auto& state : states) {
    if (state.entity == entt::null || !registry->valid(state.entity)) {
      continue;
    }
    auto* positionable = registry->try_get<Positionable>(state.entity);
    if (!positionable) {
      continue;
    }
    positionable->pos = state.position;
    positionable->rotate = state.rotate;
    positionable->scale = state.scale;
    positionable->damage();
  }
}

} // namespace

void
EngineGui::setSceneEditorOpen(bool open)
{
  if (sceneEditorOpen == open) {
    return;
  }
  sceneEditorOpen = open;

  auto* controls = engine ? engine->getControls() : nullptr;
  auto* world = engine ? engine->getWorld() : nullptr;
  if (open) {
    // The sidebar and the editor both want the left edge; close the narrow
    // developer menu so the outliner has room.
    menuVisible = false;
    captureSceneBaseline();
    sceneSimulationPaused = true;
    if (world) {
      world->setSimulationPaused(true);
    }
    sceneAddComponentOpen = false;
    sceneAddComponentEntity = entt::null;
    sceneGizmoHoverAxis = -1;
    sceneGizmoDragAxis = -1;
    sceneGizmoEntity = entt::null;
    sceneCameraDragActive = false;
    sceneInspectorEditBefore.reset();
    if (controls) {
      controls->beginPointerMode();
    }
  } else {
    if (sceneGizmoDragAxis >= 0) {
      // Closing mid-drag should still commit the last previewed transform.
      endSceneGizmoDrag();
    }
    // Close is a cancel: revert everything edited since the last Save.
    restoreSceneBaseline();
    if (world) {
      world->setSimulationPaused(false);
    }
    sceneGizmoHoverAxis = -1;
    sceneCameraDragActive = false;
    sceneAddComponentOpen = false;
    sceneAddComponentEntity = entt::null;
    sceneInspectorEditBefore.reset();
    sceneModelPathEntity = entt::null;
    if (controls) {
      controls->endPointerMode();
    }
  }
}

bool
EngineGui::isSceneEntitySelected(entt::entity entity) const
{
  return std::find(sceneSelectionSet.begin(),
                   sceneSelectionSet.end(),
                   entity) != sceneSelectionSet.end();
}

bool
EngineGui::sceneStructureLocked() const
{
  auto client = engine ? engine->getClient() : nullptr;
  // Structural edits (create/delete/reparent) are not part of the world-sync
  // protocol; only transforms are. Avoid desyncing a live session.
  return client && client->isConnected();
}

void
EngineGui::selectSceneEntity(entt::entity entity, bool additive)
{
  if (entity == entt::null || !registry->valid(entity) ||
      !registry->any_of<Persistable>(entity)) {
    if (!additive) {
      sceneSelectionSet.clear();
      sceneSelection = entt::null;
    }
    return;
  }

  if (!additive) {
    sceneSelectionSet.clear();
    sceneSelectionSet.push_back(entity);
    sceneSelection = entity;
  } else {
    const auto existing =
      std::find(sceneSelectionSet.begin(), sceneSelectionSet.end(), entity);
    if (existing == sceneSelectionSet.end()) {
      sceneSelectionSet.push_back(entity);
      sceneSelection = entity;
    } else {
      sceneSelectionSet.erase(existing);
      if (sceneSelection == entity) {
        sceneSelection =
          sceneSelectionSet.empty() ? entt::null : sceneSelectionSet.back();
      }
    }
  }

  sceneAddComponentOpen = false;
  sceneAddComponentEntity = entt::null;
  sceneGizmoHoverAxis = -1;
  sceneInspectorEditBefore.reset();
}

void
EngineGui::pruneSceneSelection()
{
  // The screenshot/debug hooks set sceneSelection directly; keep the set and
  // the primary selection in sync on the next frame.
  if (sceneSelection != entt::null && registry->valid(sceneSelection) &&
      registry->any_of<Persistable>(sceneSelection) &&
      !isSceneEntitySelected(sceneSelection)) {
    sceneSelectionSet.push_back(sceneSelection);
  }

  sceneSelectionSet.erase(
    std::remove_if(sceneSelectionSet.begin(),
                   sceneSelectionSet.end(),
                   [&](entt::entity entity) {
                     return entity == entt::null ||
                            !registry->valid(entity) ||
                            !registry->any_of<Persistable>(entity);
                   }),
    sceneSelectionSet.end());

  if (sceneSelection == entt::null ||
      !isSceneEntitySelected(sceneSelection)) {
    sceneSelection =
      sceneSelectionSet.empty() ? entt::null : sceneSelectionSet.back();
  }
}

std::vector<EngineGui::SceneEntitySnapshot>
EngineGui::captureSceneSnapshot()
{
  std::vector<SceneEntitySnapshot> snapshotList;
  for (auto [entity, persistable] : registry->view<Persistable>().each()) {
    SceneEntitySnapshot snapshot;
    snapshot.entityId = persistable.entityId;

    if (auto* model = registry->try_get<Model>(entity)) {
      snapshot.hasModel = true;
      snapshot.modelPath = model->path;
      snapshot.modelNode = model->node;
    }
    if (auto* positionable = registry->try_get<Positionable>(entity)) {
      snapshot.hasPositionable = true;
      snapshot.position = positionable->pos;
      snapshot.origin = positionable->origin;
      snapshot.rotation = positionable->rotate;
      snapshot.scale = positionable->scale;
    }
    if (auto* light = registry->try_get<Light>(entity)) {
      snapshot.hasLight = true;
      snapshot.lightColor = light->color;
    }
    if (auto* door = registry->try_get<Door>(entity)) {
      snapshot.door = *door;
    }
    if (auto* key = registry->try_get<Key>(entity)) {
      snapshot.key = *key;
    }
    if (auto* lock = registry->try_get<Lock>(entity)) {
      snapshot.lock = *lock;
    }
    if (auto* parent = registry->try_get<Parent>(entity)) {
      snapshot.parent = *parent;
    }
    if (auto* rotate = registry->try_get<RotateMovement>(entity)) {
      snapshot.rotateMovement = *rotate;
    }
    if (auto* translate = registry->try_get<TranslateMovement>(entity)) {
      snapshot.translateMovement = *translate;
    }
    if (auto* script = registry->try_get<Scriptable>(entity)) {
      snapshot.hasScriptable = true;
      snapshot.script = script->getScript();
      snapshot.scriptLanguage = script->language;
    }
    if (auto* bootable = registry->try_get<Bootable>(entity)) {
      snapshot.hasBootable = true;
      snapshot.bootCmd = bootable->cmd;
      snapshot.bootArgs = bootable->args;
      snapshot.bootKillOnExit = bootable->killOnExit;
      snapshot.bootTransparent = bootable->transparent;
      snapshot.bootOnStartup = bootable->bootOnStartup;
      snapshot.bootName = bootable->name;
      snapshot.bootWidth = bootable->getWidth();
      snapshot.bootHeight = bootable->getHeight();
      snapshot.bootX = bootable->x;
      snapshot.bootY = bootable->y;
    }

    snapshotList.push_back(std::move(snapshot));
  }
  return snapshotList;
}

void
EngineGui::captureSceneBaseline()
{
  sceneBaseline = captureSceneSnapshot();
  sceneBaselineValid = true;
}

void
EngineGui::restoreSceneSnapshot(
  const std::vector<SceneEntitySnapshot>& snapshots,
  bool persist,
  bool clearHistory)
{

  sceneGizmoDragAxis = -1;
  sceneGizmoEntity = entt::null;
  sceneGizmoHoverAxis = -1;
  sceneGizmoTargets.clear();
  sceneGizmoStartPositions.clear();
  sceneGizmoStartRotations.clear();
  sceneGizmoStartScales.clear();
  sceneCameraDragActive = false;

  std::unordered_set<int64_t> baselineIds;
  for (const auto& snapshot : snapshots) {
    baselineIds.insert(snapshot.entityId);
  }

  std::vector<entt::entity> currentEntities;
  for (auto [entity, persistable] : registry->view<Persistable>().each()) {
    currentEntities.push_back(entity);
  }
  for (const entt::entity entity : currentEntities) {
    auto* persistable = registry->try_get<Persistable>(entity);
    if (persistable && !baselineIds.contains(persistable->entityId) &&
        !registry->any_of<WaylandApp::Component>(entity) &&
        !registry->any_of<MultiPlayer::RemoteApp::Component>(entity)) {
      registry->depersist(entity);
    }
  }

  std::unordered_map<int64_t, entt::entity> entitiesById;
  for (auto [entity, persistable] : registry->view<Persistable>().each()) {
    entitiesById[persistable.entityId] = entity;
  }
  for (const auto& snapshot : snapshots) {
    if (!entitiesById.contains(snapshot.entityId)) {
      entitiesById[snapshot.entityId] =
        registry->createPersistentWithId(snapshot.entityId);
    }
  }

  std::vector<entt::entity> transformChanged;
  for (const auto& snapshot : snapshots) {
    const entt::entity entity = entitiesById[snapshot.entityId];

    auto* model = registry->try_get<Model>(entity);
    if (snapshot.hasModel) {
      if (!model || model->path != snapshot.modelPath ||
          model->node != snapshot.modelNode) {
        registry->emplace_or_replace<Model>(
          entity, snapshot.modelPath, snapshot.modelNode);
      }
    } else if (model) {
      registry->removePersistent<Model>(entity);
    }

    auto* positionable = registry->try_get<Positionable>(entity);
    if (snapshot.hasPositionable) {
      if (!positionable) {
        registry->emplace<Positionable>(entity,
                                       snapshot.position,
                                       snapshot.origin,
                                       snapshot.rotation,
                                       snapshot.scale);
        transformChanged.push_back(entity);
      } else if (positionable->pos != snapshot.position ||
                 positionable->origin != snapshot.origin ||
                 positionable->rotate != snapshot.rotation ||
                 positionable->scale != snapshot.scale) {
        positionable->pos = snapshot.position;
        positionable->origin = snapshot.origin;
        positionable->rotate = snapshot.rotation;
        positionable->scale = snapshot.scale;
        positionable->damage();
        transformChanged.push_back(entity);
      }
    } else if (positionable) {
      registry->removePersistent<Positionable>(entity);
    }

    if (snapshot.hasLight) {
      if (auto* light = registry->try_get<Light>(entity)) {
        light->color = snapshot.lightColor;
      } else {
        registry->emplace<Light>(entity, snapshot.lightColor);
      }
    } else if (registry->any_of<Light>(entity)) {
      registry->removePersistent<Light>(entity);
    }

    if (snapshot.door.has_value()) {
      if (auto* door = registry->try_get<Door>(entity)) {
        *door = snapshot.door.value();
      } else {
        registry->emplace<Door>(entity, snapshot.door.value());
      }
    } else if (registry->any_of<Door>(entity)) {
      registry->removePersistent<Door>(entity);
    }

    if (snapshot.key.has_value()) {
      if (auto* key = registry->try_get<Key>(entity)) {
        *key = snapshot.key.value();
      } else {
        registry->emplace<Key>(entity, snapshot.key.value());
      }
    } else if (registry->any_of<Key>(entity)) {
      registry->removePersistent<Key>(entity);
    }

    if (snapshot.lock.has_value()) {
      if (auto* lock = registry->try_get<Lock>(entity)) {
        *lock = snapshot.lock.value();
      } else {
        registry->emplace<Lock>(entity, snapshot.lock.value());
      }
    } else if (registry->any_of<Lock>(entity)) {
      registry->removePersistent<Lock>(entity);
    }

    if (snapshot.parent.has_value()) {
      if (auto* parent = registry->try_get<Parent>(entity)) {
        *parent = snapshot.parent.value();
      } else {
        registry->emplace<Parent>(entity, snapshot.parent.value());
      }
    } else if (registry->any_of<Parent>(entity)) {
      registry->removePersistent<Parent>(entity);
    }

    if (snapshot.rotateMovement.has_value()) {
      if (auto* rotate = registry->try_get<RotateMovement>(entity)) {
        *rotate = snapshot.rotateMovement.value();
      } else {
        registry->emplace<RotateMovement>(
          entity, snapshot.rotateMovement.value());
      }
    } else if (registry->any_of<RotateMovement>(entity)) {
      registry->removePersistent<RotateMovement>(entity);
    }

    if (snapshot.translateMovement.has_value()) {
      if (auto* translate = registry->try_get<TranslateMovement>(entity)) {
        *translate = snapshot.translateMovement.value();
      } else {
        registry->emplace<TranslateMovement>(
          entity, snapshot.translateMovement.value());
      }
    } else if (registry->any_of<TranslateMovement>(entity)) {
      registry->removePersistent<TranslateMovement>(entity);
    }

    auto* script = registry->try_get<Scriptable>(entity);
    if (snapshot.hasScriptable) {
      if (!script) {
        registry->emplace<Scriptable>(
          entity, snapshot.script, snapshot.scriptLanguage);
      } else {
        if (script->language != snapshot.scriptLanguage) {
          script->language = snapshot.scriptLanguage;
        }
        if (script->getScript() != snapshot.script) {
          script->setScript(snapshot.script);
        }
      }
    } else if (script) {
      registry->removePersistent<Scriptable>(entity);
    }

    auto* bootable = registry->try_get<Bootable>(entity);
    if (snapshot.hasBootable) {
      if (!bootable) {
        registry->emplace<Bootable>(entity,
                                    snapshot.bootCmd,
                                    snapshot.bootArgs,
                                    snapshot.bootKillOnExit,
                                    std::nullopt,
                                    snapshot.bootTransparent,
                                    snapshot.bootName,
                                    snapshot.bootOnStartup,
                                    snapshot.bootWidth,
                                    snapshot.bootHeight,
                                    snapshot.bootX,
                                    snapshot.bootY);
      } else {
        bootable->cmd = snapshot.bootCmd;
        bootable->args = snapshot.bootArgs;
        bootable->killOnExit = snapshot.bootKillOnExit;
        bootable->transparent = snapshot.bootTransparent;
        bootable->bootOnStartup = snapshot.bootOnStartup;
        bootable->name = snapshot.bootName;
        bootable->x = snapshot.bootX;
        bootable->y = snapshot.bootY;
        if (bootable->getWidth() != snapshot.bootWidth ||
            bootable->getHeight() != snapshot.bootHeight) {
          systems::resizeBootable(registry,
                                  entity,
                                  snapshot.bootWidth,
                                  snapshot.bootHeight);
        }
      }
    } else if (bootable) {
      registry->removePersistent<Bootable>(entity);
    }
  }

  sceneSelectionSet.clear();
  sceneSelection = entt::null;
  sceneAddComponentOpen = false;
  sceneAddComponentEntity = entt::null;
  sceneInspectorEditBefore.reset();
  if (clearHistory) {
    sceneUndoStack.clear();
    sceneRedoStack.clear();
  }

  // Baseline restores persist immediately so Close cannot leave DB drift.
  // Undo/redo snapshots stay in memory until the user presses Save.
  if (persist) {
    registry->saveAll();
  }
  for (const entt::entity entity : transformChanged) {
    if (registry->valid(entity)) {
      commitSceneTransform(entity);
    }
  }
}

void
EngineGui::restoreSceneBaseline()
{
  if (!sceneBaselineValid) {
    return;
  }
  restoreSceneSnapshot(sceneBaseline, true, true);
}

void
EngineGui::saveSceneChanges()
{
  registry->saveAll();
  captureSceneBaseline();
}

void
EngineGui::runSceneSoak()
{
  if (!sceneSoakEnabled) {
    return;
  }
  if (sceneSoakWaitFrames > 0) {
    --sceneSoakWaitFrames;
    return;
  }

  const auto wait = [&](int frames) { sceneSoakWaitFrames = frames; };
  const auto selectEntity = [&](entt::entity entity) {
    sceneSelectionSet.clear();
    sceneSelection = entt::null;
    if (entity != entt::null && registry->valid(entity) &&
        registry->any_of<Persistable>(entity)) {
      sceneSelectionSet.push_back(entity);
      sceneSelection = entity;
    }
  };

  switch (sceneSoakStep) {
    case 0:
      if (!sceneEditorOpen) {
        setSceneEditorOpen(true);
      }
      sceneSoakInitialBaseline = captureSceneSnapshot();
      sceneSoakIds.clear();
      for (auto [entity, persistable] :
           registry->view<Persistable>().each()) {
        sceneSoakIds.push_back(persistable.entityId);
      }
      std::sort(sceneSoakIds.begin(), sceneSoakIds.end());
      sceneSoakIndex = 0;
      sceneSoakStep = 1;
      wait(2);
      break;
    case 1:
      if (sceneSoakIndex < sceneSoakIds.size()) {
        if (auto entity = registry->locateEntity(
              static_cast<int>(sceneSoakIds[sceneSoakIndex]))) {
          selectEntity(entity.value());
        }
        ++sceneSoakIndex;
        wait(2);
      } else {
        sceneSoakStep = 2;
        wait(2);
      }
      break;
    case 2:
      createNewEntity();
      sceneSoakEntity = sceneSelection;
      sceneSoakEntityId = 0;
      if (auto* persistable =
            registry->try_get<Persistable>(sceneSoakEntity)) {
        sceneSoakEntityId = persistable->entityId;
      }
      sceneSoakStep = 3;
      wait(2);
      break;
    case 3:
      if (sceneSoakEntity != entt::null &&
          registry->valid(sceneSoakEntity)) {
        const auto before = captureSceneSnapshot();
        const entt::entity e = sceneSoakEntity;
        registry->emplace_or_replace<Model>(e, "vox/bed.obj");
        if (auto* light = registry->try_get<Light>(e)) {
          light->color = glm::vec3(1.0f, 0.8f, 0.6f);
        } else {
          registry->emplace<Light>(e, glm::vec3(1.0f, 0.8f, 0.6f));
        }
        registry->emplace_or_replace<RotateMovement>(
          e, 15.0, 10.0, glm::vec3(0.0f, 1.0f, 0.0f));
        registry->emplace_or_replace<TranslateMovement>(
          e, glm::vec3(0.0f, 0.1f, 0.0f), 1.0);
        registry->emplace_or_replace<Door>(
          e,
          Door{ RotateMovement{ 90.0, 45.0, glm::vec3(0.0f, 1.0f, 0.0f) },
                RotateMovement{ 0.0, 45.0, glm::vec3(0.0f, 1.0f, 0.0f) },
                DoorState::CLOSED });
        registry->emplace_or_replace<Key>(
          e,
          Key{ 0,
               TurnState::UNTURNED,
               RotateMovement{ 90.0, 45.0, glm::vec3(0.0f, 1.0f, 0.0f) },
               RotateMovement{ 0.0, 45.0, glm::vec3(0.0f, 1.0f, 0.0f) } });
        registry->emplace_or_replace<Lock>(
          e,
          Lock{ glm::vec3(0.0f),
                glm::vec3(0.1f),
                LockState::UNLOCKED });
        registry->emplace_or_replace<Parent>(e, Parent{});
        if (auto* script = registry->try_get<Scriptable>(e)) {
          script->language = ScriptLanguage::CPP;
        } else {
          registry->emplace<Scriptable>(e, "", ScriptLanguage::CPP);
        }
        registry->emplace_or_replace<Bootable>(
          e,
          Bootable("true",
                   "",
                   false,
                   std::nullopt,
                   false,
                   std::optional<std::string>("soak"),
                   false));
        pushSceneStructureCommand("Soak Add Components", before);
        selectEntity(e);
      }
      sceneSoakStep = 4;
      wait(4);
      break;
    case 4:
      duplicateSelectedSceneEntities();
      sceneSoakStep = 5;
      wait(3);
      break;
    case 5:
      deleteSelectedSceneEntities();
      sceneSoakStep = 6;
      wait(3);
      break;
    case 6:
    case 7:
    case 8:
      undoSceneEdit();
      ++sceneSoakStep;
      wait(3);
      break;
    case 9:
      redoSceneEdit();
      sceneSoakStep = 10;
      wait(3);
      break;
    case 10:
      if (sceneSoakEntityId != 0) {
        if (auto entity = registry->locateEntity(
              static_cast<int>(sceneSoakEntityId))) {
          sceneSoakEntity = entity.value();
        }
      }
      selectEntity(sceneSoakEntity);
      copySelectedSceneEntities();
      sceneSoakStep = 11;
      wait(2);
      break;
    case 11:
      pasteSceneEntities();
      sceneSoakStep = 12;
      wait(3);
      break;
    case 12:
      deleteSelectedSceneEntities();
      sceneSoakStep = 13;
      wait(3);
      break;
    case 13:
      undoSceneEdit();
      sceneSoakStep = 14;
      wait(3);
      break;
    case 14:
      sceneGizmoMode = SceneGizmoMode::Rotate;
      sceneSoakStep = 15;
      wait(2);
      break;
    case 15:
      sceneGizmoMode = SceneGizmoMode::Scale;
      sceneSoakStep = 16;
      wait(2);
      break;
    case 16:
      sceneGizmoMode = SceneGizmoMode::Translate;
      // Exercise cache invalidation + deferred GL deletion repeatedly.
      if (sceneSoakEntity != entt::null &&
          registry->valid(sceneSoakEntity) &&
          registry->any_of<Model>(sceneSoakEntity)) {
        const auto before = captureSceneSnapshot();
        for (int i = 0; i < 3; ++i) {
          Model::invalidateCache("vox/bed.obj", "");
          registry->emplace_or_replace<Model>(
            sceneSoakEntity, "vox/bed.obj");
        }
        pushSceneStructureCommand("Soak Reload Model", before);
      }
      sceneSoakStep = 17;
      wait(4);
      break;
    case 17:
      saveSceneChanges();
      sceneSoakStep = 18;
      wait(3);
      break;
    case 18:
      setSceneEditorOpen(false);
      sceneSoakStep = 19;
      wait(4);
      break;
    case 19:
      setSceneEditorOpen(true);
      sceneSoakStep = 20;
      wait(4);
      break;
    case 20:
      if (!sceneSoakIds.empty()) {
        if (auto entity =
              registry->locateEntity(static_cast<int>(sceneSoakIds.front()))) {
          selectEntity(entity.value());
        }
      }
      sceneSoakStep = 21;
      wait(3);
      break;
    case 21:
      setSceneEditorOpen(false);
      // Put the database back exactly as the soak found it, even if the run
      // accidentally pointed at a real config.
      restoreSceneSnapshot(sceneSoakInitialBaseline, true, true);
      sceneBaselineValid = false;
      sceneSoakEnabled = false;
      spdlog::info("SCENE_SOAK PASS entities={}", sceneSoakIds.size());
      if (engine) {
        engine->requestQuit();
      }
      break;
    default:
      sceneSoakEnabled = false;
      break;
  }
}

void
EngineGui::pushSceneStructureCommand(
  const std::string& label,
  const std::vector<SceneEntitySnapshot>& before)
{
  auto after = captureSceneSnapshot();
  pushSceneCommand(
    SceneCommand{ label,
                  [this, before]() {
                    restoreSceneSnapshot(before, false, false);
                  },
                  [this, after]() {
                    restoreSceneSnapshot(after, false, false);
                  } });
}

entt::entity
EngineGui::createSceneEntityFromSnapshot(
  const SceneEntitySnapshot& snapshot,
  const glm::vec3& offset)
{
  const entt::entity entity = registry->createPersistent();

  if (snapshot.hasModel) {
    registry->emplace<Model>(
      entity, snapshot.modelPath, snapshot.modelNode);
  }
  if (snapshot.hasPositionable) {
    registry->emplace<Positionable>(entity,
                                   snapshot.position + offset,
                                   snapshot.origin,
                                   snapshot.rotation,
                                   snapshot.scale);
  }
  if (snapshot.hasLight) {
    registry->emplace<Light>(entity, snapshot.lightColor);
  }
  if (snapshot.door.has_value()) {
    registry->emplace<Door>(entity, snapshot.door.value());
  }
  if (snapshot.key.has_value()) {
    registry->emplace<Key>(entity, snapshot.key.value());
  }
  if (snapshot.lock.has_value()) {
    registry->emplace<Lock>(entity, snapshot.lock.value());
  }
  if (snapshot.rotateMovement.has_value()) {
    registry->emplace<RotateMovement>(
      entity, snapshot.rotateMovement.value());
  }
  if (snapshot.translateMovement.has_value()) {
    registry->emplace<TranslateMovement>(
      entity, snapshot.translateMovement.value());
  }
  if (snapshot.hasScriptable) {
    registry->emplace<Scriptable>(
      entity, snapshot.script, snapshot.scriptLanguage);
  }
  if (snapshot.hasBootable) {
    registry->emplace<Bootable>(entity,
                                snapshot.bootCmd,
                                snapshot.bootArgs,
                                snapshot.bootKillOnExit,
                                std::nullopt,
                                snapshot.bootTransparent,
                                snapshot.bootName,
                                snapshot.bootOnStartup,
                                snapshot.bootWidth,
                                snapshot.bootHeight,
                                snapshot.bootX,
                                snapshot.bootY);
  }
  return entity;
}

void
EngineGui::copySelectedSceneEntities()
{
  pruneSceneSelection();
  std::unordered_set<int64_t> copiedIds;
  for (const entt::entity entity : sceneSelectionSet) {
    if (auto* persistable = registry->try_get<Persistable>(entity)) {
      copiedIds.insert(persistable->entityId);
    }
    sceneCollectDescendantIds(registry, entity, copiedIds);
  }
  if (copiedIds.empty() && sceneSelection != entt::null) {
    if (auto* persistable = registry->try_get<Persistable>(sceneSelection)) {
      copiedIds.insert(persistable->entityId);
      sceneCollectDescendantIds(registry, sceneSelection, copiedIds);
    }
  }

  sceneClipboard.clear();
  for (const auto& snapshot : captureSceneSnapshot()) {
    if (copiedIds.contains(snapshot.entityId)) {
      sceneClipboard.push_back(snapshot);
    }
  }
}

void
EngineGui::pasteSceneEntities()
{
  if (sceneClipboard.empty()) {
  if (sceneStructureLocked()) {
    return;
  }

    return;
  }
  const auto before = captureSceneSnapshot();
  const glm::vec3 offset(0.5f, 0.0f, 0.5f);

  std::unordered_map<int64_t, entt::entity> newIds;
  std::vector<entt::entity> created;
  created.reserve(sceneClipboard.size());
  for (const auto& snapshot : sceneClipboard) {
    const entt::entity entity = createSceneEntityFromSnapshot(snapshot, offset);
    newIds[snapshot.entityId] = entity;
    created.push_back(entity);
  }

  // Rebuild Parent links with the newly created entity IDs. Children that
  // were not in the copied selection are dropped.
  for (size_t i = 0; i < sceneClipboard.size(); ++i) {
    const auto& snapshot = sceneClipboard[i];
    if (!snapshot.parent.has_value()) {
      continue;
    }
    std::vector<int> children;
    for (const int oldChildId : snapshot.parent->childrenIds) {
      const auto mapped = newIds.find(static_cast<int64_t>(oldChildId));
      if (mapped == newIds.end()) {
        continue;
      }
      const auto& persistable = registry->get<Persistable>(mapped->second);
      children.push_back(static_cast<int>(persistable.entityId));
    }
    registry->emplace<Parent>(created[i], Parent{ children });
  }

  if (created.empty()) {
    return;
  }
  sceneSelectionSet = created;
  sceneSelection = created.back();
  sceneAddComponentOpen = false;
  sceneAddComponentEntity = entt::null;
  pushSceneStructureCommand("Paste Entities", before);
}

void
EngineGui::discardSceneChangesIfOpen()
{
  if (!sceneEditorOpen) {
    return;
  }
  restoreSceneBaseline();
  sceneEditorOpen = false;
}

void
EngineGui::deleteSelectedSceneEntities()
{
  pruneSceneSelection();
  if (sceneStructureLocked()) {
    return;
  }

  const auto before = captureSceneSnapshot();

  std::unordered_set<int64_t> ids;
  for (const entt::entity entity : sceneSelectionSet) {
    if (auto* persistable = registry->try_get<Persistable>(entity)) {
      ids.insert(persistable->entityId);
    }
    sceneCollectDescendantIds(registry, entity, ids);
  }
  if (ids.empty()) {
    return;
  }

  for (auto [entity, parent] : registry->view<Parent>().each()) {
    parent.childrenIds.erase(
      std::remove_if(parent.childrenIds.begin(),
                     parent.childrenIds.end(),
                     [&](int childId) {
                       return ids.contains(static_cast<int64_t>(childId));
                     }),
      parent.childrenIds.end());
  }

  std::vector<entt::entity> victims;
  victims.reserve(ids.size());
  for (const int64_t id : ids) {
    if (auto entity = registry->locateEntity(static_cast<int>(id))) {
      victims.push_back(entity.value());
    }
  }
  for (const entt::entity entity : victims) {
    if (registry->valid(entity) && registry->any_of<Persistable>(entity)) {
      registry->depersist(entity);
    }
  }

  sceneSelectionSet.clear();
  sceneSelection = entt::null;
  sceneGizmoDragAxis = -1;
  sceneGizmoEntity = entt::null;
  sceneGizmoHoverAxis = -1;
  sceneGizmoTargets.clear();
  sceneGizmoStartPositions.clear();
  sceneGizmoStartRotations.clear();
  sceneGizmoStartScales.clear();
  pushSceneStructureCommand("Delete Entity", before);
}

void
EngineGui::duplicateSelectedSceneEntities()
{
  pruneSceneSelection();
  if (sceneStructureLocked()) {
    return;
  }

  const auto before = captureSceneSnapshot();

  std::vector<entt::entity> sources = sceneSelectionSet;
  if (sources.empty() && sceneSelection != entt::null) {
    sources.push_back(sceneSelection);
  }

  std::vector<entt::entity> copies;
  copies.reserve(sources.size());
  for (const entt::entity source : sources) {
    if (source != entt::null && registry->valid(source)) {
      const entt::entity copy = duplicateEntity(source);
      if (copy != entt::null) {
        copies.push_back(copy);
      }
    }
  }
  if (copies.empty()) {
    return;
  }

  sceneSelectionSet = copies;
  sceneSelection = copies.back();
  sceneAddComponentOpen = false;
  sceneAddComponentEntity = entt::null;
  pushSceneStructureCommand("Duplicate Entity", before);
}

bool
EngineGui::reparentSceneEntity(entt::entity child, entt::entity newParent)
{
  if (child == entt::null || !registry->valid(child) ||
      !registry->any_of<Persistable>(child) ||
      (newParent != entt::null && child == newParent)) {
    return false;
  }
  if (newParent != entt::null) {
    if (!registry->valid(newParent) ||
        !registry->any_of<Persistable>(newParent) ||
        sceneIsDescendantOf(registry, newParent, child)) {
      return false;
    }
  }

  auto& childPersistable = registry->get<Persistable>(child);
  sceneRemoveChildFromAllParents(registry, childPersistable.entityId);

  if (newParent == entt::null) {
    return true;
  }

  if (!registry->any_of<Parent>(newParent)) {
    registry->emplace<Parent>(newParent);
  }
  auto& parent = registry->get<Parent>(newParent);
  const int childId = static_cast<int>(childPersistable.entityId);
  if (std::find(parent.childrenIds.begin(), parent.childrenIds.end(), childId) ==
      parent.childrenIds.end()) {
    parent.childrenIds.push_back(childId);
  }
  return true;
}

void
EngineGui::applySceneReparent(entt::entity child, entt::entity newParent)
{
  if (child == entt::null || !registry->valid(child)) {
  if (sceneStructureLocked()) {
    return;
  }

    return;
  }
  const entt::entity oldParent = sceneParentEntity(registry, child);
  if (oldParent == newParent) {
    return;
  }
  if (!reparentSceneEntity(child, newParent)) {
    return;
  }
  pushSceneCommand(
    SceneCommand{ "Reparent",
                  [this, child, oldParent]() {
                    if (registry->valid(child)) {
                      reparentSceneEntity(child, oldParent);
                    }
                  },
                  [this, child, newParent]() {
                    if (registry->valid(child)) {
                      reparentSceneEntity(child, newParent);
                    }
                  } });
}

void
EngineGui::pushSceneCommand(SceneCommand command)
{
  sceneRedoStack.clear();
  sceneUndoStack.push_back(std::move(command));
  constexpr std::size_t kMaxUndo = 100;
  if (sceneUndoStack.size() > kMaxUndo) {
    sceneUndoStack.erase(sceneUndoStack.begin());
  }
}

void
EngineGui::undoSceneEdit()
{
  if (sceneUndoStack.empty()) {
    return;
  }
  SceneCommand command = std::move(sceneUndoStack.back());
  sceneUndoStack.pop_back();
  if (command.undo) {
    command.undo();
  }
  sceneRedoStack.push_back(std::move(command));
}

void
EngineGui::redoSceneEdit()
{
  if (sceneRedoStack.empty()) {
    return;
  }
  SceneCommand command = std::move(sceneRedoStack.back());
  sceneRedoStack.pop_back();
  if (command.redo) {
    command.redo();
  }
  sceneUndoStack.push_back(std::move(command));
}

entt::entity
EngineGui::duplicateEntity(entt::entity source)
{
  if (source == entt::null || !registry->valid(source) ||
      !registry->any_of<Persistable>(source)) {
    return entt::null;
  }

  const entt::entity duplicate = registry->createPersistent();

  if (auto* model = registry->try_get<Model>(source)) {
    registry->emplace<Model>(duplicate, model->path, model->node);
  }
  if (auto* positionable = registry->try_get<Positionable>(source)) {
    const float offset =
      0.5f * std::max(0.05f, std::abs(positionable->scale));
    registry->emplace<Positionable>(
      duplicate,
      positionable->pos + glm::vec3(offset, 0.0f, 0.0f),
      positionable->origin,
      positionable->rotate,
      positionable->scale);
  }
  if (auto* light = registry->try_get<Light>(source)) {
    registry->emplace<Light>(duplicate, light->color);
  }
  if (auto* rotate = registry->try_get<RotateMovement>(source)) {
    registry->emplace<RotateMovement>(
      duplicate,
      RotateMovement{ rotate->degrees, rotate->degreesPerSecond, rotate->axis });
  }
  if (auto* translate = registry->try_get<TranslateMovement>(source)) {
    registry->emplace<TranslateMovement>(
      duplicate,
      TranslateMovement{ translate->delta, translate->unitsPerSecond });
  }
  if (auto* door = registry->try_get<Door>(source)) {
    registry->emplace<Door>(
      duplicate,
      Door{ RotateMovement{ door->openMovement.degrees,
                            door->openMovement.degreesPerSecond,
                            door->openMovement.axis },
            RotateMovement{ door->closeMovement.degrees,
                            door->closeMovement.degreesPerSecond,
                            door->closeMovement.axis },
            door->state });
  }
  if (auto* key = registry->try_get<Key>(source)) {
    registry->emplace<Key>(
      duplicate,
      Key{ key->lockable,
           key->state,
           RotateMovement{ key->turnMovement.degrees,
                           key->turnMovement.degreesPerSecond,
                           key->turnMovement.axis },
           RotateMovement{ key->unturnMovement.degrees,
                           key->unturnMovement.degreesPerSecond,
                           key->unturnMovement.axis } });
  }
  if (auto* lock = registry->try_get<Lock>(source)) {
    registry->emplace<Lock>(
      duplicate, Lock{ lock->position, lock->tolerance, lock->state });
  }
  if (auto* script = registry->try_get<Scriptable>(source)) {
    registry->emplace<Scriptable>(
      duplicate, script->getScript(), script->language);
  }

  // Parent and Bootable are intentionally not copied yet: duplicating a
  // hierarchy or launching a second application needs its own semantics.
  return duplicate;
}

void
EngineGui::renderSceneToolbar(const ImVec2& pos, const ImVec2& size)
{
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::Begin("##hm_scene_toolbar",
               nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoScrollbar);
  const auto selectionValid = [&]() {
    return sceneSelection != entt::null && registry->valid(sceneSelection) &&
           registry->any_of<Persistable>(sceneSelection);
  };

  ImGui::TextUnformatted("Scene Editor");
  ImGui::SameLine();
  const bool structureLocked = sceneStructureLocked();
  ImGui::BeginDisabled(structureLocked);
  if (ImGui::Button("New")) {
    createNewEntity();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip(
      "Create an empty scene entity with a transform in front of the camera.");
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(!selectionValid());
  if (ImGui::Button("Duplicate")) {
    duplicateSelectedSceneEntities();
  }
  ImGui::SameLine();
  if (ImGui::Button("Delete")) {
    if (selectionValid()) {
      deleteSelectedSceneEntities();
    }
  }
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button("Save")) {
    saveSceneChanges();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Save scene. Close without Save restores the last saved state.");
  }
  ImGui::SameLine();
  if (ImGui::Button("Close")) {
    setSceneEditorOpen(false);
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Discard changes since the last Save and close.");
  }

  ImGui::SameLine();
  if (ImGui::Button(sceneSimulationPaused ? "Resume" : "Pause")) {
    sceneSimulationPaused = !sceneSimulationPaused;
    if (auto* world = engine ? engine->getWorld() : nullptr) {
      world->setSimulationPaused(sceneSimulationPaused);
    }
  }

  ImGui::SameLine();
  const auto modeButton = [&](const char* label, SceneGizmoMode mode) {
    const bool active = sceneGizmoMode == mode;
    if (active) {
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.42f, 0.68f, 1.0f));
    }
    if (ImGui::Button(label) && sceneGizmoDragAxis < 0) {
      sceneGizmoMode = mode;
    }
    if (active) {
      ImGui::PopStyleColor();
    }
  };
  modeButton("Move", SceneGizmoMode::Translate);
  ImGui::SameLine();
  modeButton("Rotate", SceneGizmoMode::Rotate);
  ImGui::SameLine();
  modeButton("Scale", SceneGizmoMode::Scale);

  ImGui::SameLine();
  ImGui::BeginDisabled(structureLocked || sceneUndoStack.empty());
  if (ImGui::Button("Undo")) {
    undoSceneEdit();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(structureLocked || sceneRedoStack.empty());
  if (ImGui::Button("Redo")) {
    redoSceneEdit();
  }
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::TextDisabled("%zu entities", registry->storage<Persistable>().size());
  if (structureLocked) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.35f, 1.0f),
                       "| multiplayer: structure locked");
  }
  if (selectionValid()) {
    const auto& persistable = registry->get<Persistable>(sceneSelection);
    ImGui::SameLine();
    if (sceneSelectionSet.size() > 1) {
      ImGui::TextDisabled("| %zu selected", sceneSelectionSet.size());
    } else {
      ImGui::TextDisabled("| selected #%lld", (long long)persistable.entityId);
    }
    ImGui::SameLine();
    const char* gizmoAction = sceneGizmoMode == SceneGizmoMode::Rotate
                                ? "rotate"
                                : (sceneGizmoMode == SceneGizmoMode::Scale
                                     ? "scale"
                                     : "move");
    ImGui::TextDisabled("| drag X/Y/Z to %s", gizmoAction);
  }
  ImGui::End();
  ImGui::PopStyleVar();
}

void
EngineGui::renderSceneOutliner(const ImVec2& pos, const ImVec2& size)
{
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  ImGui::Begin("Outliner",
               nullptr,
               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoCollapse);

  const bool structureLocked = sceneStructureLocked();
  ImGui::SetNextItemWidth(-1.0f);
  ImGui::InputTextWithHint("##scene_filter",
                           "Search entities...",
                           sceneFilter,
                           IM_ARRAYSIZE(sceneFilter));
  ImGui::Checkbox("Apps", &sceneShowAppEntities);
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip(
      "Show persisted Bootable app definitions (not only running windows).");
  }

  struct SceneNode
  {
    entt::entity entity;
    int64_t id;
    std::string label;
    std::string tag;
  };

  std::vector<SceneNode> nodes;
  for (auto [entity, persistable] : registry->view<Persistable>().each()) {
    nodes.push_back(SceneNode{ entity,
                               persistable.entityId,
                               sceneEntityLabel(registry, entity),
                               sceneEntityTypeTag(registry, entity) });
  }
  std::sort(nodes.begin(),
            nodes.end(),
            [](const SceneNode& a, const SceneNode& b) { return a.id < b.id; });

  if (sceneSelection != entt::null &&
      (!registry->valid(sceneSelection) ||
       !registry->any_of<Persistable>(sceneSelection))) {
    sceneSelection = entt::null;
  }

  ImGui::Separator();
  ImGui::BeginChild("##scene_outliner_list", ImVec2(0.0f, 0.0f), false);

  std::unordered_map<int64_t, size_t> indexById;
  for (size_t i = 0; i < nodes.size(); ++i) {
    indexById[nodes[i].id] = i;
  }

  const std::string filterLower = sceneLower(sceneFilter);

  const auto drawRow = [&](const SceneNode& node, int depth) {
    if (!sceneShowAppEntities && registry->any_of<Bootable>(node.entity)) {
      return;
    }
    if (!sceneEntityMatches(registry, node.entity, node.id, filterLower)) {
      return;
    }
    if (depth > 0) {
      ImGui::Indent(14.0f);
    }
    ImGui::PushID(static_cast<int>(node.id));
    const bool selected = isSceneEntitySelected(node.entity);
    const std::string text = "[" + node.tag + "] " + node.label + "  #" +
                             std::to_string(node.id) + "###scene_node";
    if (ImGui::Selectable(text.c_str(), selected)) {
      selectSceneEntity(node.entity, ImGui::GetIO().KeyCtrl);
    }
    if (ImGui::IsItemHovered()) {
      if (auto* bootable = registry->try_get<Bootable>(node.entity)) {
        ImGui::SetTooltip("cmd: %s %s\n%s\npid: %s",
                          bootable->cmd.c_str(),
                          bootable->args.c_str(),
                          bootable->bootOnStartup ? "boot on startup: yes"
                                                  : "boot on startup: no",
                          bootable->pid.has_value() ? "running"
                                                    : "not running");
      }
    }
    if (!structureLocked && ImGui::BeginDragDropSource()) {
      const int64_t childId = node.id;
      ImGui::SetDragDropPayload(
        "HM_SCENE_ENTITY", &childId, sizeof(childId));
      ImGui::Text("[%s] %s", node.tag.c_str(), node.label.c_str());
      ImGui::EndDragDropSource();
    }
    if (!structureLocked && ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload("HM_SCENE_ENTITY")) {
        if (payload->DataSize == static_cast<int>(sizeof(int64_t))) {
          int64_t childId = 0;
          std::memcpy(&childId, payload->Data, sizeof(childId));
          if (auto child = registry->locateEntity(static_cast<int>(childId))) {
            applySceneReparent(child.value(), node.entity);
          }
        }
      }
      ImGui::EndDragDropTarget();
    }
    if (ImGui::BeginPopupContextItem()) {
      if (!structureLocked && ImGui::MenuItem("Unparent")) {
        applySceneReparent(node.entity, entt::null);
      }
      if (ImGui::MenuItem("Focus in Inspector")) {
        selectSceneEntity(node.entity, false);
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
    if (depth > 0) {
      ImGui::Unindent(14.0f);
    }
  };

  if (!filterLower.empty()) {
    for (const auto& node : nodes) {
      drawRow(node, 0);
    }
  } else {
    std::unordered_map<int64_t, std::vector<int64_t>> children;
    std::unordered_set<int64_t> hasParent;
    for (const auto& node : nodes) {
      if (auto* parent = registry->try_get<Parent>(node.entity)) {
        for (const int childId : parent->childrenIds) {
          if (childId == node.id ||
              indexById.find(childId) == indexById.end()) {
            continue;
          }
          children[node.id].push_back(childId);
          hasParent.insert(childId);
        }
      }
    }

    std::unordered_set<int64_t> visited;
    std::function<void(const SceneNode&, int)> drawTree =
      [&](const SceneNode& node, int depth) {
        if (!visited.insert(node.id).second) {
          return;
        }
        drawRow(node, depth);
        const auto childrenIt = children.find(node.id);
        if (childrenIt == children.end()) {
          return;
        }
        for (const int64_t childId : childrenIt->second) {
          const auto childIt = indexById.find(childId);
          if (childIt != indexById.end()) {
            drawTree(nodes[childIt->second], depth + 1);
          }
        }
      };

    for (const auto& node : nodes) {
      if (!hasParent.contains(node.id)) {
        drawTree(node, 0);
      }
    }
    // Defensive: malformed/cyclic Parent data must still leave every entity
    // reachable in the outliner.
    for (const auto& node : nodes) {
      if (!visited.contains(node.id)) {
        drawTree(node, 0);
      }
    }
  }

  ImGui::EndChild();
  ImGui::End();
}

void
EngineGui::renderSceneInspector(const ImVec2& pos, const ImVec2& size)
{
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  ImGui::Begin("Inspector",
               nullptr,
               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoCollapse);

  if (sceneSelection == entt::null || !registry->valid(sceneSelection) ||
      !registry->any_of<Persistable>(sceneSelection)) {
    sceneSelection = entt::null;
    ImGui::TextDisabled("Select an entity in the Outliner.");
    ImGui::TextDisabled("New creates an entity with a transform.");
    ImGui::End();
    return;
  }

  const auto& persistable = registry->get<Persistable>(sceneSelection);
  ImGui::TextUnformatted(sceneEntityLabel(registry, sceneSelection).c_str());
  ImGui::TextDisabled("Entity #%lld  (raw %d)",
                      (long long)persistable.entityId,
                      (int)entt::to_integral(sceneSelection));
  if (sceneSelectionSet.size() > 1) {
    ImGui::TextDisabled("%zu entities selected; editing the primary.",
                        sceneSelectionSet.size());
  }
  ImGui::Separator();

  const bool structureLocked = sceneStructureLocked();
  ImGui::BeginDisabled(structureLocked);
  if (ImGui::Button("Duplicate")) {
    duplicateSelectedSceneEntities();
  }
  ImGui::SameLine();
  if (ImGui::Button("Delete")) {
    deleteSelectedSceneEntities();
    ImGui::End();
    return;
  }
  ImGui::SameLine();
  if (ImGui::Button("Unparent")) {
    applySceneReparent(sceneSelection, entt::null);
  }
  ImGui::EndDisabled();
  ImGui::Separator();

  ImGui::BeginDisabled(structureLocked);
  renderComponentPanel(sceneSelection);

  ImGui::Separator();
  if (ImGui::Button("+ Add Component", ImVec2(-1.0f, 0.0f))) {
    sceneAddComponentOpen = true;
    sceneAddComponentEntity = sceneSelection;
  }
  if (sceneAddComponentOpen && sceneAddComponentEntity == sceneSelection) {
    if (ImGui::Button("Cancel##scene_add_component")) {
      sceneAddComponentOpen = false;
      sceneAddComponentEntity = entt::null;
    }
    addComponentPanel(sceneSelection, sceneAddComponentOpen);
  }
  ImGui::EndDisabled();

  ImGui::End();
}

void
EngineGui::refreshSceneAssets()
{
  sceneAssets.clear();

  const std::unordered_set<std::string> extensions = {
    ".obj",  ".fbx", ".gltf", ".glb", ".dae", ".blend", ".stl",
    ".ply",  ".3ds", ".x",    ".3mf", ".pmx", ".vrm",   ".lwo",
    ".lws",  ".md5mesh", ".smd", ".ms3d", ".b3d", ".ase"
  };

  std::vector<std::filesystem::path> roots;
  std::error_code ec;
  for (const char* candidate : { "vox", "assets", "models" }) {
    if (std::filesystem::is_directory(candidate, ec)) {
      roots.emplace_back(candidate);
    }
  }
  if (const char* extra = std::getenv("HACKMATRIX_ASSET_DIR")) {
    if (*extra != '\0' && std::filesystem::is_directory(extra, ec)) {
      roots.emplace_back(extra);
    }
  }

  for (const auto& root : roots) {
    std::filesystem::recursive_directory_iterator it(
      root, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end && !ec; it.increment(ec)) {
      if (!it->is_regular_file(ec)) {
        continue;
      }
      std::string extension = sceneLower(it->path().extension().string());
      if (!extensions.contains(extension)) {
        continue;
      }
      sceneAssets.push_back(it->path().generic_string());
    }
  }

  std::sort(sceneAssets.begin(), sceneAssets.end());
  sceneAssets.erase(std::unique(sceneAssets.begin(), sceneAssets.end()),
                    sceneAssets.end());
  sceneAssetsScannedAt = nowSeconds();
}

void
EngineGui::importSceneAsset(const std::string& path)
{
  if (path.empty()) {
  if (sceneStructureLocked()) {
    return;
  }

    return;
  }
  const auto before = captureSceneSnapshot();
  const entt::entity entity = registry->createPersistent();
  glm::vec3 spawn(0.0f);
  if (auto* camera = engine ? engine->getCamera() : nullptr) {
    spawn = camera->position + camera->front * 3.0f;
  }
  registry->emplace<Positionable>(
    entity, spawn, glm::vec3(0.0f), glm::vec3(0.0f), 1.0f);
  registry->emplace<Model>(entity, path);
  selectSceneEntity(entity, false);
  pushSceneStructureCommand("Import Model", before);
}

void
EngineGui::importSceneAssetAsParts(const std::string& path)
{
  const auto before = captureSceneSnapshot();
  if (sceneStructureLocked()) {
    return;
  }

  Assimp::Importer importer;
  const aiScene* scene = importer.ReadFile(
    path,
    aiProcess_Triangulate | aiProcess_FlipUVs | aiProcess_GenSmoothNormals |
      aiProcess_JoinIdenticalVertices);
  if (scene == nullptr || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0 ||
      scene->mRootNode == nullptr) {
    spdlog::warn("Scene import failed for {}: {}",
                 path,
                 importer.GetErrorString());
    importSceneAsset(path);
    return;
  }

  const auto toGlm = [](const aiMatrix4x4& matrix) {
    // Assimp stores matrices row-major; GLM is column-major.
    return glm::mat4(matrix.a1,
                     matrix.b1,
                     matrix.c1,
                     matrix.d1,
                     matrix.a2,
                     matrix.b2,
                     matrix.c2,
                     matrix.d2,
                     matrix.a3,
                     matrix.b3,
                     matrix.c3,
                     matrix.d3,
                     matrix.a4,
                     matrix.b4,
                     matrix.c4,
                     matrix.d4);
  };

  std::vector<entt::entity> created;
  std::function<void(aiNode*, const glm::mat4&, entt::entity)> visit =
    [&](aiNode* node, const glm::mat4& parentWorld, entt::entity parentEntity) {
      if (node == nullptr) {
        return;
      }
      const glm::mat4 world =
        parentWorld * toGlm(node->mTransformation);
      const std::string nodeName = node->mName.C_Str();
      entt::entity createdEntity = entt::null;
      if (node->mNumMeshes > 0 && !nodeName.empty()) {
        glm::vec3 translation(0.0f);
        glm::vec3 scale(1.0f);
        glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec3 skew(0.0f);
        glm::vec4 perspective(0.0f);
        glm::decompose(
          world, scale, rotation, translation, skew, perspective);

        const entt::entity entity = registry->createPersistent();
        const float uniformScale =
          (std::abs(scale.x) + std::abs(scale.y) + std::abs(scale.z)) / 3.0f;
        registry->emplace<Positionable>(
          entity,
          translation,
          glm::vec3(0.0f),
          glm::degrees(glm::eulerAngles(rotation)),
          std::max(0.001f, uniformScale));
        registry->emplace<Model>(entity, path, nodeName);
        createdEntity = entity;
        created.push_back(entity);

        if (parentEntity != entt::null && registry->valid(parentEntity)) {
          if (!registry->any_of<Parent>(parentEntity)) {
            registry->emplace<Parent>(parentEntity);
          }
          auto& parent = registry->get<Parent>(parentEntity);
          const int childId = static_cast<int>(
            registry->get<Persistable>(entity).entityId);
          if (std::find(parent.childrenIds.begin(),
                        parent.childrenIds.end(),
                        childId) == parent.childrenIds.end()) {
            parent.childrenIds.push_back(childId);
          }
        }
      }
      for (unsigned int i = 0; i < node->mNumChildren; ++i) {
        visit(node->mChildren[i],
              world,
              createdEntity != entt::null ? createdEntity : parentEntity);
      }
    };
  visit(scene->mRootNode, glm::mat4(1.0f), entt::null);

  if (created.empty()) {
    importSceneAsset(path);
    return;
  }
  sceneSelectionSet = created;
  sceneSelection = created.back();
  sceneAddComponentOpen = false;
  sceneAddComponentEntity = entt::null;
  pushSceneStructureCommand("Import Scene", before);
}

void
EngineGui::renderSceneAssetBrowser(const ImVec2& pos, const ImVec2& size)
{
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  ImGui::Begin("Assets",
               nullptr,
               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoCollapse);

  if (sceneAssetsScannedAt < 0.0) {
    refreshSceneAssets();
  }

  if (ImGui::Button("Refresh")) {
    refreshSceneAssets();
  }
  ImGui::SameLine();
  ImGui::Checkbox("Import as parts", &sceneImportAsParts);
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Create one entity per Assimp node (static transforms).");
  }

  ImGui::SetNextItemWidth(-1.0f);
  ImGui::InputTextWithHint("##scene_asset_filter",
                           "Search assets...",
                           sceneAssetFilter,
                           IM_ARRAYSIZE(sceneAssetFilter));

  const std::string filter = sceneLower(sceneAssetFilter);
  ImGui::Separator();
  ImGui::BeginChild("##scene_asset_list", ImVec2(0.0f, 0.0f), false);
  if (sceneAssets.empty()) {
    ImGui::TextDisabled("No models found.");
    ImGui::TextDisabled("Put OBJ/FBX/glTF files in vox/.");
  }
  for (std::size_t i = 0; i < sceneAssets.size(); ++i) {
    const std::string& asset = sceneAssets[i];
    const std::string label =
      std::filesystem::path(asset).filename().string();
    if (!filter.empty() && sceneLower(asset).find(filter) == std::string::npos) {
      continue;
    }
    ImGui::PushID(static_cast<int>(i));
    const std::string selectable = label + "##asset";
    ImGui::Selectable(selectable.c_str(), false);
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", asset.c_str());
    }
    const bool doubleClicked = ImGui::IsItemHovered() &&
                               ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 42.0f);
    ImGui::BeginDisabled(sceneStructureLocked());
    const bool addClicked = ImGui::SmallButton("Add");
    ImGui::EndDisabled();
    if ((doubleClicked || addClicked) && !sceneStructureLocked()) {
      if (sceneImportAsParts) {
        importSceneAssetAsParts(asset);
      } else {
        importSceneAsset(asset);
      }
    }
    ImGui::PopID();
  }
  ImGui::EndChild();
  ImGui::End();
}

void
EngineGui::handleSceneCameraInput(const ImVec2& mouse, bool mouseInView)
{
  auto* camera = engine ? engine->getCamera() : nullptr;
  if (!camera) {
    sceneCameraDragActive = false;
    return;
  }

  const ImGuiIO& io = ImGui::GetIO();
  const bool popupOpen =
    ImGui::IsPopupOpen("",
                       ImGuiPopupFlags_AnyPopupId |
                         ImGuiPopupFlags_AnyPopupLevel);
  const bool textInput = ImGui::IsAnyItemActive() || io.WantTextInput;

  // WASD pans the camera. Keep it disabled while typing or navigating a popup.
  if (!popupOpen && !textInput && !io.KeyAlt) {
    const bool forward = ImGui::IsKeyDown(ImGuiKey_W);
    const bool back = ImGui::IsKeyDown(ImGuiKey_S);
    const bool left = ImGui::IsKeyDown(ImGuiKey_A);
    const bool right = ImGui::IsKeyDown(ImGuiKey_D);
    if (forward || back || left || right) {
      camera->handleTranslateForce(forward, back, left, right, false, false);
    }
  }

  if (sceneCameraDragActive) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
      sceneCameraDragActive = false;
      return;
    }
    if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
      // Match free-look: screen Y is top-down, camera pitch is world-up.
      camera->handleRotateForce(io.MouseDelta.x, -io.MouseDelta.y);
    }
    return;
  }

  if (!popupOpen && mouseInView &&
      ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
    sceneCameraDragActive = true;
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  }
}

entt::entity
EngineGui::pickSceneEntity(float mouseX, float mouseY)
{
  auto* camera = engine ? engine->getCamera() : nullptr;
  if (!camera) {
    return entt::null;
  }

  const Ray ray = createMouseRay(mouseX,
                                 mouseY,
                                 SCREEN_WIDTH,
                                 SCREEN_HEIGHT,
                                 camera->getProjectionMatrix(),
                                 camera->getViewMatrix());

  entt::entity best = entt::null;
  float bestDistance = std::numeric_limits<float>::max();

  for (auto [entity, positionable, model] :
       registry->view<Positionable, Model>().each()) {
    auto* sphere = registry->try_get<BoundingSphere>(entity);
    if (!sphere) {
      systems::emplaceBoundingSphere(registry, entity);
      sphere = registry->try_get<BoundingSphere>(entity);
    }
    if (!sphere) {
      continue;
    }
    if (!systems::intersect(*sphere, ray.origin, ray.direction, 100000.0f)) {
      continue;
    }
    // Approximate depth along the ray; good enough to pick the front-most
    // bounding sphere when several overlap.
    const float distance =
      glm::dot(sphere->center - ray.origin, ray.direction);
    if (distance >= 0.0f && distance < bestDistance) {
      bestDistance = distance;
      best = entity;
    }
  }
  return best;
}

void
EngineGui::renderSceneGizmo(const ImVec2& clipMin, const ImVec2& clipMax)
{
  if (sceneSelection == entt::null || !registry->valid(sceneSelection)) {
    return;
  }
  auto* positionable = registry->try_get<Positionable>(sceneSelection);
  auto* camera = engine ? engine->getCamera() : nullptr;
  if (!positionable || !camera) {
    return;
  }

  const glm::mat4& projection = camera->getProjectionMatrix();
  const glm::mat4& view = camera->getViewMatrix();
  ImVec2 origin;
  if (!sceneProjectToScreen(projection, view, positionable->pos, origin)) {
    return;
  }

  const float distance =
    std::max(0.05f, glm::length(positionable->pos - camera->position));
  const float p11 = std::abs(projection[1][1]);
  const float worldPerPixel =
    p11 > 1e-6f ? (2.0f * distance) / (p11 * SCREEN_HEIGHT) : 0.0f;
  if (worldPerPixel <= 0.0f) {
    return;
  }

  ImDrawList* draw = ImGui::GetForegroundDrawList();
  draw->PushClipRect(clipMin, clipMax, true);

  if (sceneGizmoMode == SceneGizmoMode::Rotate) {
    const float radius = worldPerPixel * 70.0f;
    constexpr int segments = 48;
    for (int axis = 0; axis < 3; ++axis) {
      const bool active = sceneGizmoDragAxis == axis ||
                          (sceneGizmoDragAxis < 0 &&
                           sceneGizmoHoverAxis == axis);
      ImVec2 previous;
      bool hasPrevious = false;
      for (int i = 0; i <= segments; ++i) {
        const float angle =
          (2.0f * kGizmoPi * static_cast<float>(i)) / segments;
        const glm::vec3 world =
          positionable->pos +
          (kGizmoCircleA[axis] * std::cos(angle) +
           kGizmoCircleB[axis] * std::sin(angle)) *
            radius;
        ImVec2 point;
        if (!sceneProjectToScreen(projection, view, world, point)) {
          hasPrevious = false;
          continue;
        }
        if (hasPrevious) {
          draw->AddLine(previous,
                        point,
                        kGizmoColors[axis],
                        active ? 3.0f : 1.5f);
        }
        previous = point;
        hasPrevious = true;
      }
    }
  } else {
    const float axisLength = worldPerPixel * 90.0f;
    for (int axis = 0; axis < 3; ++axis) {
      ImVec2 axisEnd;
      if (!sceneProjectToScreen(
            projection,
            view,
            positionable->pos + kGizmoAxes[axis] * axisLength,
            axisEnd)) {
        continue;
      }
      const bool active = sceneGizmoDragAxis == axis ||
                          (sceneGizmoDragAxis < 0 &&
                           sceneGizmoHoverAxis == axis);
      draw->AddLine(origin, axisEnd, kGizmoColors[axis], active ? 4.0f : 2.0f);
      if (sceneGizmoMode == SceneGizmoMode::Scale) {
        const float half = active ? 5.0f : 4.0f;
        draw->AddRectFilled(ImVec2(axisEnd.x - half, axisEnd.y - half),
                            ImVec2(axisEnd.x + half, axisEnd.y + half),
                            kGizmoColors[axis]);
      } else {
        draw->AddCircleFilled(axisEnd, active ? 6.0f : 4.0f, kGizmoColors[axis]);
      }
      draw->AddText(ImVec2(axisEnd.x + 5.0f, axisEnd.y - 7.0f),
                    kGizmoColors[axis],
                    kGizmoNames[axis]);
    }
  }

  draw->AddCircleFilled(origin, 4.0f, IM_COL32(245, 245, 245, 245));
  draw->PopClipRect();
}

bool
EngineGui::handleSceneGizmoInput(const ImVec2& mouse, bool mouseInView)
{
  if (sceneGizmoDragAxis >= 0) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      endSceneGizmoDrag();
      return true;
    }
    updateSceneGizmoDrag(mouse);
    return true;
  }

  sceneGizmoHoverAxis = -1;
  if (!mouseInView || sceneSelection == entt::null ||
      !registry->valid(sceneSelection)) {
    return false;
  }
  auto* positionable = registry->try_get<Positionable>(sceneSelection);
  auto* camera = engine ? engine->getCamera() : nullptr;
  if (!positionable || !camera) {
    return false;
  }

  const glm::mat4& projection = camera->getProjectionMatrix();
  const glm::mat4& view = camera->getViewMatrix();
  ImVec2 origin;
  if (!sceneProjectToScreen(projection, view, positionable->pos, origin)) {
    return false;
  }

  const float distance =
    std::max(0.05f, glm::length(positionable->pos - camera->position));
  const float p11 = std::abs(projection[1][1]);
  const float worldPerPixel =
    p11 > 1e-6f ? (2.0f * distance) / (p11 * SCREEN_HEIGHT) : 0.0f;
  if (worldPerPixel <= 0.0f) {
    return false;
  }

  int bestAxis = -1;
  float bestDistance = 9.0f;
  glm::vec2 bestScreenDirection(0.0f);

  if (sceneGizmoMode == SceneGizmoMode::Rotate) {
    const float radius = worldPerPixel * 70.0f;
    constexpr int segments = 48;
    for (int axis = 0; axis < 3; ++axis) {
      ImVec2 previous;
      bool hasPrevious = false;
      for (int i = 0; i <= segments; ++i) {
        const float angle =
          (2.0f * kGizmoPi * static_cast<float>(i)) / segments;
        const glm::vec3 world =
          positionable->pos +
          (kGizmoCircleA[axis] * std::cos(angle) +
           kGizmoCircleB[axis] * std::sin(angle)) *
            radius;
        ImVec2 point;
        if (!sceneProjectToScreen(projection, view, world, point)) {
          hasPrevious = false;
          continue;
        }
        if (hasPrevious) {
          const float hitDistance =
            sceneDistanceToSegment(mouse, previous, point);
          if (hitDistance < bestDistance) {
            bestDistance = hitDistance;
            bestAxis = axis;
          }
        }
        previous = point;
        hasPrevious = true;
      }
    }
  } else {
    const float axisLength = worldPerPixel * 90.0f;
    for (int axis = 0; axis < 3; ++axis) {
      ImVec2 axisEnd;
      if (!sceneProjectToScreen(
            projection,
            view,
            positionable->pos + kGizmoAxes[axis] * axisLength,
            axisEnd)) {
        continue;
      }
      const float dx = axisEnd.x - origin.x;
      const float dy = axisEnd.y - origin.y;
      const float screenLength = std::hypot(dx, dy);
      // A nearly camera-facing axis has almost no screen length and cannot be
      // dragged reliably; leave it out of hit testing.
      if (screenLength < 8.0f) {
        continue;
      }
      const float hitDistance = sceneDistanceToSegment(mouse, origin, axisEnd);
      if (hitDistance < bestDistance) {
        bestDistance = hitDistance;
        bestAxis = axis;
        bestScreenDirection = glm::vec2(dx / screenLength, dy / screenLength);
      }
    }
  }

  if (bestAxis < 0) {
    return false;
  }

  sceneGizmoHoverAxis = bestAxis;
  ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    return false;
  }

  sceneGizmoDragAxis = bestAxis;
  sceneGizmoEntity = sceneSelection;
  sceneGizmoStartMouse = mouse;
  sceneGizmoStartOrigin = origin;
  sceneGizmoStartAngle =
    std::atan2(mouse.y - origin.y, mouse.x - origin.x);
  sceneGizmoStartRadiusPixels =
    std::max(12.0f, std::hypot(mouse.x - origin.x, mouse.y - origin.y));
  sceneGizmoAxisScreen = bestScreenDirection;
  sceneGizmoWorldPerPixel = worldPerPixel;

  sceneGizmoTargets.clear();
  sceneGizmoStartPositions.clear();
  sceneGizmoStartRotations.clear();
  sceneGizmoStartScales.clear();

  std::unordered_set<int64_t> targetIds;
  const auto addTarget = [&](entt::entity candidate) {
    if (candidate == entt::null || !registry->valid(candidate) ||
        !registry->any_of<Positionable, Persistable>(candidate)) {
      return;
    }
    targetIds.insert(registry->get<Persistable>(candidate).entityId);
  };
  std::vector<entt::entity> selectedRoots;
  if (sceneSelectionSet.empty()) {
    selectedRoots.push_back(sceneSelection);
  } else {
    selectedRoots = sceneSelectionSet;
  }
  for (const entt::entity selected : selectedRoots) {
    addTarget(selected);
    sceneCollectDescendantIds(registry, selected, targetIds);
  }

  glm::vec3 pivot(0.0f);
  int pivotCount = 0;
  for (const entt::entity selected : selectedRoots) {
    if (auto* selectedPositionable = registry->try_get<Positionable>(selected)) {
      pivot += selectedPositionable->pos;
      ++pivotCount;
    }
  }
  sceneGizmoPivot = pivotCount > 0
                      ? pivot / static_cast<float>(pivotCount)
                      : positionable->pos;

  for (const int64_t id : targetIds) {
    auto entity = registry->locateEntity(static_cast<int>(id));
    if (!entity.has_value()) {
      continue;
    }
    auto* target = registry->try_get<Positionable>(entity.value());
    if (!target) {
      continue;
    }
    sceneGizmoTargets.push_back(entity.value());
    sceneGizmoStartPositions[entity.value()] = target->pos;
    sceneGizmoStartRotations[entity.value()] = target->rotate;
    sceneGizmoStartScales[entity.value()] = target->scale;
  }

  if (sceneGizmoTargets.empty()) {
    sceneGizmoDragAxis = -1;
    sceneGizmoEntity = entt::null;
    return false;
  }
  return true;
}

void
EngineGui::updateSceneGizmoDrag(const ImVec2& mouse)
{
  if (sceneGizmoDragAxis < 0 || sceneGizmoEntity == entt::null ||
      !registry->valid(sceneGizmoEntity)) {
    sceneGizmoDragAxis = -1;
    sceneGizmoEntity = entt::null;
    return;
  }
  auto* positionable = registry->try_get<Positionable>(sceneGizmoEntity);
  if (!positionable) {
    sceneGizmoDragAxis = -1;
    sceneGizmoEntity = entt::null;
    return;
  }

  if (sceneGizmoMode == SceneGizmoMode::Translate) {
    const float dx = mouse.x - sceneGizmoStartMouse.x;
    const float dy = mouse.y - sceneGizmoStartMouse.y;
    const float pixelsAlongAxis =
      dx * sceneGizmoAxisScreen.x + dy * sceneGizmoAxisScreen.y;
    float worldDelta = pixelsAlongAxis * sceneGizmoWorldPerPixel;
    if (ImGui::GetIO().KeyShift) {
      constexpr float kTranslateSnap = 0.25f;
      worldDelta =
        std::round(worldDelta / kTranslateSnap) * kTranslateSnap;
    }
    const glm::vec3 offset =
      kGizmoAxes[sceneGizmoDragAxis] * worldDelta;
    for (const entt::entity target : sceneGizmoTargets) {
      auto* targetPositionable = registry->try_get<Positionable>(target);
      const auto start = sceneGizmoStartPositions.find(target);
      if (!targetPositionable || start == sceneGizmoStartPositions.end()) {
        continue;
      }
      targetPositionable->pos = start->second + offset;
      targetPositionable->damage();
    }
  } else if (sceneGizmoMode == SceneGizmoMode::Rotate) {
    const float angle =
      std::atan2(mouse.y - sceneGizmoStartOrigin.y,
                 mouse.x - sceneGizmoStartOrigin.x);
    float delta = angle - sceneGizmoStartAngle;
    while (delta > kGizmoPi) {
      delta -= 2.0f * kGizmoPi;
    }
    while (delta < -kGizmoPi) {
      delta += 2.0f * kGizmoPi;
    }
    float degrees = glm::degrees(delta);
    if (ImGui::GetIO().KeyShift) {
      constexpr float kRotateSnap = 15.0f;
      degrees = std::round(degrees / kRotateSnap) * kRotateSnap;
    }
    const glm::quat deltaRotation = glm::angleAxis(
      glm::radians(degrees), kGizmoAxes[sceneGizmoDragAxis]);
    for (const entt::entity target : sceneGizmoTargets) {
      auto* targetPositionable = registry->try_get<Positionable>(target);
      const auto startPosition = sceneGizmoStartPositions.find(target);
      const auto startRotation = sceneGizmoStartRotations.find(target);
      if (!targetPositionable ||
          startPosition == sceneGizmoStartPositions.end() ||
          startRotation == sceneGizmoStartRotations.end()) {
        continue;
      }
      targetPositionable->pos =
        sceneGizmoPivot +
        deltaRotation * (startPosition->second - sceneGizmoPivot);
      const glm::quat startQuat =
        glm::quat(glm::radians(startRotation->second));
      targetPositionable->rotate =
        glm::degrees(glm::eulerAngles(deltaRotation * startQuat));
      targetPositionable->damage();
    }
  } else {
    const float radius =
      std::hypot(mouse.x - sceneGizmoStartOrigin.x,
                 mouse.y - sceneGizmoStartOrigin.y);
    float factor = radius / sceneGizmoStartRadiusPixels;
    if (ImGui::GetIO().KeyShift) {
      constexpr float kScaleSnap = 0.1f;
      factor = std::max(0.01f,
                        std::round(factor / kScaleSnap) * kScaleSnap);
    }
    for (const entt::entity target : sceneGizmoTargets) {
      auto* targetPositionable = registry->try_get<Positionable>(target);
      const auto startPosition = sceneGizmoStartPositions.find(target);
      const auto startScale = sceneGizmoStartScales.find(target);
      if (!targetPositionable ||
          startPosition == sceneGizmoStartPositions.end() ||
          startScale == sceneGizmoStartScales.end()) {
        continue;
      }
      targetPositionable->pos =
        sceneGizmoPivot +
        (startPosition->second - sceneGizmoPivot) * factor;
      targetPositionable->scale =
        std::clamp(startScale->second * factor, 0.01f, 1000.0f);
      targetPositionable->damage();
    }
  }
}

void
EngineGui::endSceneGizmoDrag()
{
  const std::vector<entt::entity> edited = sceneGizmoTargets;
  std::vector<SceneTransformState> before;
  std::vector<SceneTransformState> after;
  bool changed = false;
  before.reserve(edited.size());
  after.reserve(edited.size());
  for (const entt::entity entity : edited) {
    auto* positionable = registry->try_get<Positionable>(entity);
    const auto startPosition = sceneGizmoStartPositions.find(entity);
    const auto startRotation = sceneGizmoStartRotations.find(entity);
    const auto startScale = sceneGizmoStartScales.find(entity);
    if (!positionable || startPosition == sceneGizmoStartPositions.end() ||
        startRotation == sceneGizmoStartRotations.end() ||
        startScale == sceneGizmoStartScales.end()) {
      continue;
    }
    before.push_back(SceneTransformState{ entity,
                                          startPosition->second,
                                          startRotation->second,
                                          startScale->second });
    after.push_back(SceneTransformState{
      entity, positionable->pos, positionable->rotate, positionable->scale });
    if (positionable->pos != startPosition->second ||
        positionable->rotate != startRotation->second ||
        positionable->scale != startScale->second) {
      changed = true;
    }
  }

  if (changed) {
    const char* label = sceneGizmoMode == SceneGizmoMode::Rotate
                          ? "Rotate"
                          : (sceneGizmoMode == SceneGizmoMode::Scale ? "Scale"
                                                                      : "Move");
    pushSceneCommand(
      SceneCommand{ label,
                    [this, before]() {
                      sceneApplyTransformStates(registry, before);
                      for (const auto& state : before) {
                        if (registry->valid(state.entity)) {
                          commitSceneTransform(state.entity);
                        }
                      }
                    },
                    [this, after]() {
                      sceneApplyTransformStates(registry, after);
                      for (const auto& state : after) {
                        if (registry->valid(state.entity)) {
                          commitSceneTransform(state.entity);
                        }
                      }
                    } });
  }

  sceneGizmoDragAxis = -1;
  sceneGizmoEntity = entt::null;
  sceneGizmoHoverAxis = -1;
  sceneGizmoTargets.clear();
  sceneGizmoStartPositions.clear();
  sceneGizmoStartRotations.clear();
  sceneGizmoStartScales.clear();
  for (const entt::entity entity : edited) {
    if (entity != entt::null && registry->valid(entity)) {
      commitSceneTransform(entity);
    }
  }
}

void
EngineGui::commitSceneTransform(entt::entity entity)
{
  auto* positionable = registry->try_get<Positionable>(entity);
  auto client = engine ? engine->getClient() : nullptr;
  if (!positionable || !client || !client->isConnected() ||
      client->worldAuthorityID() == 0 || client->isWorldAuthority()) {
    return;
  }
  client->sendWorldEntityEdit(static_cast<std::uint32_t>(entt::to_integral(entity)),
                              positionable->pos,
                              positionable->origin,
                              positionable->rotate,
                              positionable->scale);
}

void
EngineGui::drawSceneSelectionOverlay(const ImVec2& clipMin,
                                     const ImVec2& clipMax)
{
  if (sceneSelection == entt::null || !registry->valid(sceneSelection) ||
      !registry->all_of<Model, Positionable>(sceneSelection)) {
    return;
  }

  auto* sphere = registry->try_get<BoundingSphere>(sceneSelection);
  if (!sphere) {
    systems::emplaceBoundingSphere(registry, sceneSelection);
    sphere = registry->try_get<BoundingSphere>(sceneSelection);
  }
  auto* camera = engine ? engine->getCamera() : nullptr;
  if (!sphere || !camera) {
    return;
  }

  const glm::mat4& projection = camera->getProjectionMatrix();
  const glm::mat4& view = camera->getViewMatrix();
  const glm::vec4 clip =
    projection * view * glm::vec4(sphere->center, 1.0f);
  if (clip.w <= 0.0f) {
    return;
  }

  const float ndcX = clip.x / clip.w;
  const float ndcY = clip.y / clip.w;
  // Match createMouseRay(): the wlroots render path can flip projection Y.
  const float pointerNdcY = projection[1][1] < 0.0f ? -ndcY : ndcY;
  const float screenX = (ndcX * 0.5f + 0.5f) * SCREEN_WIDTH;
  const float screenY =
    (1.0f - (pointerNdcY * 0.5f + 0.5f)) * SCREEN_HEIGHT;
  const float radius = std::clamp(std::abs(projection[1][1]) *
                                    sphere->radius / clip.w * SCREEN_HEIGHT *
                                    0.5f,
                                  4.0f,
                                  4000.0f);

  ImDrawList* draw = ImGui::GetForegroundDrawList();
  const ImU32 color = IM_COL32(255, 196, 64, 235);
  draw->PushClipRect(clipMin, clipMax, true);
  // A large/clipped object's bounding circle can sit entirely outside the
  // viewport, so always mark the projected centre as well.
  draw->AddCircle(ImVec2(screenX, screenY), radius, color, 40, 2.0f);
  draw->AddLine(ImVec2(screenX - 10.0f, screenY),
                ImVec2(screenX - 3.0f, screenY),
                color,
                2.0f);
  draw->AddLine(ImVec2(screenX + 3.0f, screenY),
                ImVec2(screenX + 10.0f, screenY),
                color,
                2.0f);
  draw->AddLine(ImVec2(screenX, screenY - 10.0f),
                ImVec2(screenX, screenY - 3.0f),
                color,
                2.0f);
  draw->AddLine(ImVec2(screenX, screenY + 3.0f),
                ImVec2(screenX, screenY + 10.0f),
                color,
                2.0f);

  std::string selectionLabel = sceneEntityLabel(registry, sceneSelection);
  if (auto* persistable = registry->try_get<Persistable>(sceneSelection)) {
    selectionLabel += "  #" + std::to_string(persistable->entityId);
  }
  draw->AddText(ImVec2(clipMin.x + 8.0f, clipMin.y + 8.0f),
                color,
                selectionLabel.c_str());
  draw->PopClipRect();
}

void
EngineGui::renderSceneEditor()
{
  if (!sceneEditorOpen) {
    return;
  }

  pruneSceneSelection();

  // Keys are disabled while the editor is open (Engine::disableKeysIfImguiActive),
  // so this Escape is consumed here instead of opening the quit dialog.
  if (!ImGui::IsAnyItemActive() &&
      !ImGui::IsPopupOpen("",
                          ImGuiPopupFlags_AnyPopupId |
                            ImGuiPopupFlags_AnyPopupLevel) &&
      ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    setSceneEditorOpen(false);
    return;
  }

  if (sceneGizmoDragAxis < 0 && !ImGui::IsAnyItemActive() &&
      ImGui::GetIO().KeyAlt) {
    if (ImGui::IsKeyPressed(ImGuiKey_W, false)) {
      sceneGizmoMode = SceneGizmoMode::Translate;
    } else if (ImGui::IsKeyPressed(ImGuiKey_E, false)) {
      sceneGizmoMode = SceneGizmoMode::Rotate;
    } else if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
      sceneGizmoMode = SceneGizmoMode::Scale;
    }
  }
  if (!ImGui::IsAnyItemActive() &&
      !ImGui::IsPopupOpen("",
                          ImGuiPopupFlags_AnyPopupId |
                            ImGuiPopupFlags_AnyPopupLevel)) {
    if (!sceneStructureLocked()) {
      if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        deleteSelectedSceneEntities();
      }
      if (ImGui::GetIO().KeyCtrl &&
          ImGui::IsKeyPressed(ImGuiKey_D, false)) {
        duplicateSelectedSceneEntities();
      }
    }
  }
  if (!ImGui::IsAnyItemActive() && ImGui::GetIO().KeyCtrl) {
    if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
      copySelectedSceneEntities();
    } else if (ImGui::IsKeyPressed(ImGuiKey_V, false) &&
               !sceneStructureLocked()) {
      pasteSceneEntities();
    } else if (ImGui::IsKeyPressed(ImGuiKey_Z, false) &&
               !sceneStructureLocked()) {
      if (ImGui::GetIO().KeyShift) {
        redoSceneEdit();
      } else {
        undoSceneEdit();
      }
    } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false) &&
               !sceneStructureLocked()) {
      redoSceneEdit();
    }
  }

  ImGuiViewport* viewport = ImGui::GetMainViewport();
  const ImVec2 origin = viewport->WorkPos;
  const ImVec2 work = viewport->WorkSize;
  const float toolbarHeight = 42.0f;
  const float gap = 6.0f;
  const float leftWidth = std::clamp(work.x * 0.22f, 240.0f, 320.0f);
  const float rightWidth = std::clamp(work.x * 0.28f, 300.0f, 420.0f);
  const float sideTop = origin.y + toolbarHeight + gap;
  const float sideHeight = std::max(120.0f, work.y - toolbarHeight - gap * 2.0f);

  renderSceneToolbar(ImVec2(origin.x, origin.y),
                     ImVec2(work.x, toolbarHeight));
  const float outlinerHeight = std::max(150.0f, sideHeight * 0.64f);
  const float assetsHeight =
    std::max(110.0f, sideHeight - outlinerHeight - gap);
  renderSceneOutliner(ImVec2(origin.x + 30.0f, sideTop),
                      ImVec2(leftWidth, outlinerHeight));
  renderSceneAssetBrowser(ImVec2(origin.x + 30.0f, sideTop + outlinerHeight + gap),
                          ImVec2(leftWidth, assetsHeight));
  renderSceneInspector(
    ImVec2(origin.x + work.x - rightWidth - gap, sideTop),
    ImVec2(rightWidth, sideHeight));

  // Click in the open centre area to pick an entity. The panels own their
  // rectangles, so this does not steal clicks from Outliner/Inspector/toolbar.
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const float viewLeft = origin.x + 30.0f + leftWidth + gap;
  const float viewRight = origin.x + work.x - rightWidth - gap;
  const float viewBottom = sideTop + sideHeight;
  const bool mouseInView = mouse.x > viewLeft && mouse.x < viewRight &&
                           mouse.y > sideTop && mouse.y < viewBottom;

  const bool popupOpen =
    ImGui::IsPopupOpen("",
                       ImGuiPopupFlags_AnyPopupId |
                         ImGuiPopupFlags_AnyPopupLevel);
  handleSceneCameraInput(mouse, mouseInView);
  const bool gizmoCaptured =
    !popupOpen && handleSceneGizmoInput(mouse, mouseInView);
  if (!gizmoCaptured && !popupOpen &&
      ImGui::IsMouseClicked(ImGuiMouseButton_Left) && mouseInView) {
    selectSceneEntity(pickSceneEntity(mouse.x, mouse.y),
                      ImGui::GetIO().KeyCtrl);
  }

  drawSceneSelectionOverlay(ImVec2(viewLeft, sideTop),
                            ImVec2(viewRight, viewBottom));
  renderSceneGizmo(ImVec2(viewLeft, sideTop),
                   ImVec2(viewRight, viewBottom));

  ImDrawList* draw = ImGui::GetForegroundDrawList();
  draw->PushClipRect(ImVec2(viewLeft, sideTop),
                     ImVec2(viewRight, viewBottom),
                     true);
  draw->AddText(ImVec2(viewLeft + 8.0f, sideTop + 24.0f),
                IM_COL32(210, 220, 235, 190),
                "WASD move  ·  MMB drag to look  ·  Alt+W/E/R gizmo  ·  Shift snap");
  draw->PopClipRect();
}

void
EngineGui::renderChat()
{
  if (!engine) {
    chatOpen = false;
    return;
  }
  auto client = engine->getClient();
  auto wm = engine->getWindowManager();
  const bool connected = client && client->isConnected();
  const bool appFocused = wm && wm->hasCurrentOrPendingFocus();
  if (!connected || appFocused) {
    chatOpen = false;
    return;
  }

  // Headless UI test hooks.
  static bool debugChatSent = false;
  if (!debugChatSent) {
    if (const char* message = std::getenv("HACKMATRIX_DEBUG_CHAT_SEND")) {
      debugChatSent = true;
      client->sendChat(message);
    }
  }
  if (std::getenv("HACKMATRIX_DEBUG_CHAT_OPEN")) {
    chatOpen = true;
  }

  ImGuiIO& io = ImGui::GetIO();
  if (!chatOpen) {
    if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
      chatOpen = true;
      chatJustOpened = true;
      chatScrollToBottom = true;
      // Drop the 't' that opened the chat so it is not inserted into the input.
      io.ClearInputCharacters();
    }
    return;
  }

  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    chatOpen = false;
    return;
  }

  ImGuiViewport* viewport = ImGui::GetMainViewport();
  const ImVec2 size(460.0f, 280.0f);
  const ImVec2 pos(viewport->WorkPos.x + viewport->WorkSize.x - size.x - 16.0f,
                   viewport->WorkPos.y + viewport->WorkSize.y - size.y - 16.0f);
  ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
  ImGui::SetNextWindowSize(size, ImGuiCond_Always);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.05f, 0.05f, 0.07f, 0.92f));
  ImGui::Begin("##hackmatrix_chat",
               nullptr,
               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoScrollbar |
                 ImGuiWindowFlags_NoFocusOnAppearing);
  ImGui::TextUnformatted("Chat  (Enter send, Esc close)");
  ImGui::Separator();

  const float footer = ImGui::GetFrameHeightWithSpacing() + 6.0f;
  ImGui::BeginChild("##chat_log",
                    ImVec2(0.0f, -footer),
                    false,
                    ImGuiWindowFlags_NoScrollbar);
  auto log = client->chatLog();
  if (log.size() != lastChatCount) {
    lastChatCount = log.size();
    chatScrollToBottom = true;
  }
  for (const auto& entry : log) {
    if (entry.system) {
      ImGui::TextColored(ImVec4(0.65f, 0.65f, 0.65f, 1.0f),
                         "* %s",
                         entry.text.c_str());
    } else {
      ImGui::TextColored(ImVec4(0.55f, 0.80f, 1.0f, 1.0f),
                         "%s:",
                         entry.name.c_str());
      ImGui::SameLine();
      ImGui::TextWrapped("%s", entry.text.c_str());
    }
  }
  if (chatScrollToBottom) {
    ImGui::SetScrollHereY(1.0f);
    chatScrollToBottom = false;
  }
  ImGui::EndChild();

  if (chatJustOpened) {
    ImGui::SetKeyboardFocusHere();
    chatJustOpened = false;
  }
  ImGui::SetNextItemWidth(-1.0f);
  const bool submitted =
    ImGui::InputText("##chat_input",
                     chatInput,
                     sizeof(chatInput),
                     ImGuiInputTextFlags_EnterReturnsTrue);
  if (submitted) {
    if (chatInput[0] != '\0') {
      client->sendChat(chatInput);
    }
    chatInput[0] = '\0';
    chatScrollToBottom = true;
    ImGui::SetKeyboardFocusHere(-1);
  }
  ImGui::End();
  ImGui::PopStyleColor();
}

void
EngineGui::renderSceneMismatchPrompt()
{
  auto client = engine ? engine->getClient() : nullptr;
  if (client.get() != sceneMismatchClient) {
    sceneMismatchClient = client.get();
    sceneMismatchPromptOpen = false;
    sceneMismatchAccepted = false;
    sceneMismatchPopupRequested = false;
  }

  if (!client || !client->isConnected()) {
    sceneMismatchPromptOpen = false;
    sceneMismatchAccepted = false;
    sceneMismatchPopupRequested = false;
    return;
  }

  // The host/world authority defines the scene; a joining client is the one
  // that needs the confirmation. The host still sees a warning in the
  // Multiplayer panel.
  if (client->isWorldAuthority()) {
    sceneMismatchPromptOpen = false;
    sceneMismatchAccepted = false;
    sceneMismatchPopupRequested = false;
    return;
  }

  if (!client->hasSceneMismatch()) {
    sceneMismatchAccepted = false;
    return;
  }

  if (!sceneMismatchAccepted && !sceneMismatchPromptOpen) {
    sceneMismatchPromptOpen = true;
    sceneMismatchPopupRequested = true;
  }
  if (!sceneMismatchPromptOpen) {
    return;
  }

  constexpr const char* kPopupId = "Scene differs##hackmatrix_scene_mismatch";
  if (sceneMismatchPopupRequested) {
    ImGui::OpenPopup(kPopupId);
    sceneMismatchPopupRequested = false;
  }

  ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(
    ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f,
           viewport->WorkPos.y + viewport->WorkSize.y * 0.5f),
    ImGuiCond_Always,
    ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_Always);
  if (ImGui::BeginPopupModal(
        kPopupId,
        nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
          ImGuiWindowFlags_NoSavedSettings |
          ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextWrapped(
      "The scene differs, force connect may occur some experience problem. "
      "Proceed?");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (ImGui::Button("Proceed", ImVec2(110.0f, 0.0f))) {
      sceneMismatchAccepted = true;
      sceneMismatchPromptOpen = false;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      sceneMismatchAccepted = true;
      sceneMismatchPromptOpen = false;
      ImGui::CloseCurrentPopup();
      if (engine) {
        engine->requestMultiplayerDisconnect();
      }
    }
    ImGui::EndPopup();
  }
}

void
EngineGui::renderExitConfirm()
{
  if (!exitConfirmOpen) {
    return;
  }
  const bool ignoreKeys = exitConfirmIgnoreFrames > 0;
  if (exitConfirmIgnoreFrames > 0) {
    --exitConfirmIgnoreFrames;
  }
  ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(
    ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f,
           viewport->WorkPos.y + viewport->WorkSize.y * 0.5f),
    ImGuiCond_Always,
    ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(320.0f, 0.0f), ImGuiCond_Always);
  ImGui::Begin("Exit HackMatrix?",
               nullptr,
               ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_AlwaysAutoResize);
  ImGui::TextUnformatted("Are you sure you want to exit?");
  ImGui::TextDisabled("Enter = Exit, Esc = Cancel");
  ImGui::Spacing();

  // Free view hides the cursor, so Enter/Esc must also work.
  const bool confirm =
    !ignoreKeys && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
  if (confirm || ImGui::Button("Exit", ImVec2(90.0f, 0.0f))) {
    exitConfirmOpen = false;
    ImGui::End();
    if (engine) {
      engine->requestQuit();
    }
    return;
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f)) ||
      (!ignoreKeys && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
    exitConfirmOpen = false;
    if (engine) {
      if (auto* controls = engine->getControls()) {
        controls->endExitDialog();
      }
    }
  }
  ImGui::End();
}

void
EngineGui::createNewEntity()
{
  const auto before = captureSceneSnapshot();
  if (sceneStructureLocked()) {
    return;
  }

  const entt::entity newEntity = registry->createPersistent();

  // A Scene Editor entity is only useful if it can be placed in the world, so
  // start with a transform in front of the camera. Components can be added
  // afterwards from the Inspector.
  glm::vec3 spawn(0.0f);
  if (auto* camera = engine ? engine->getCamera() : nullptr) {
    spawn = camera->position + camera->front * 3.0f;
  }
  registry->emplace<Positionable>(
    newEntity, spawn, glm::vec3(0.0f), glm::vec3(0.0f), 1.0f);

  sceneSelectionSet.clear();
  sceneSelectionSet.push_back(newEntity);
  sceneSelection = newEntity;
  sceneAddComponentOpen = false;
  sceneAddComponentEntity = entt::null;
  pushSceneStructureCommand("New Entity", before);
}

void
EngineGui::addComponentPanel(entt::entity entity, bool& showAddComponentPanel)
{
  static int LIGHT_TYPE = 0;
  static int POSITIONABLE_TYPE = 1; // Adjusted indexes
  static int MODEL_TYPE = 2;
  static int ROTATE_MOVEMENT_TYPE = 3;
  static int DOOR_TYPE = 4;
  static int KEY_TYPE = 5;
  static int LOCK_TYPE = 6;
  static int PARENT_TYPE = 7;
  static int SCRIPTABLE_TYPE = 8;
  static int TRANSLATE_MOVEMENT_TYPE = 9;
  static int BOOTABLE_TYPE = 10;
  static int selectedComponentType = LIGHT_TYPE; // Initialize

  ImGui::Combo("Component Type",
               &selectedComponentType,
               "Light\0Positionable\0Model\0RotateMovement\0Door\0Key\0Lock\0Pa"
               "rent\0Scriptable\0TranslateMovement\0Bootable\0");

  if (selectedComponentType == LIGHT_TYPE) {
    static glm::vec3 lightColor = glm::vec3(1.0f, 1.0f, 1.0f); // Default color

    ImGui::ColorEdit3("Color", (float*)&lightColor);

    if (ImGui::Button("Add Light Component")) {
      const auto before = captureSceneSnapshot();
      if (auto* light = registry->try_get<Light>(entity)) {
        light->color = lightColor;
      } else {
        registry->emplace<Light>(entity, lightColor);
      }
      pushSceneStructureCommand("Add Light Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == POSITIONABLE_TYPE) {
    static glm::vec3 position = glm::vec3(0.0f);
    static glm::vec3 origin = glm::vec3(0.0f);
    static glm::vec3 rotation = glm::vec3(0.0f);
    static float scale = 1.0f;

    ImGui::InputFloat3("Position", (float*)&position);
    ImGui::InputFloat3("Origin", (float*)&origin);
    ImGui::InputFloat3("Rotation", (float*)&rotation);
    ImGui::InputFloat("Scale", &scale);

    if (ImGui::Button("Add Positionable Component")) {
      const auto before = captureSceneSnapshot();
      registry->emplace_or_replace<Positionable>(
        entity, position, origin, rotation, scale);
      pushSceneStructureCommand("Add Positionable Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == MODEL_TYPE) {
    static char modelPath[512] = "";
    ImGui::InputText("Model Path##New", modelPath, IM_ARRAYSIZE(modelPath));
    ImGui::TextDisabled("e.g. vox/model.obj (Assimp formats supported)");

    if (ImGui::Button("Add Model Component")) {
      const auto before = captureSceneSnapshot();
      registry->emplace_or_replace<Model>(entity, modelPath);
      pushSceneStructureCommand("Add Model Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == ROTATE_MOVEMENT_TYPE) {
    static float degreesToRotate = 0;
    static float degreesPerSecond = 0;
    static glm::vec3 axis = glm::vec3(0.0f);
    ImGui::InputFloat("Degrees", &degreesToRotate);
    ImGui::InputFloat("Degrees/s", &degreesPerSecond);
    ImGui::InputFloat3("Rotation Axis", glm::value_ptr(axis));

    if (ImGui::Button("Add RotateMovement Component")) {
      const auto before = captureSceneSnapshot();
      registry->emplace_or_replace<RotateMovement>(
        entity, degreesToRotate, degreesPerSecond, axis);
      pushSceneStructureCommand("Add RotateMovement Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == DOOR_TYPE) {
    static float openDegreesToRotate = 0;
    static float openDegreesPerSecond = 0;
    static float closeDegreesToRotate = 0;
    static float closeDegreesPerSecond = 0;
    static glm::vec3 openAxis = glm::vec3(0.0f);
    static glm::vec3 closeAxis = glm::vec3(0.0f);
    static DoorState doorState;

    ImGui::Text("Open RotateMovement");
    ImGui::InputFloat("Degrees##toOpen", &openDegreesToRotate);
    ImGui::InputFloat("Degrees/s##toOpen", &openDegreesPerSecond);
    ImGui::InputFloat3("Rotation Axis##toOpen", glm::value_ptr(openAxis));

    ImGui::Text("Closed RotateMovement");
    ImGui::InputFloat("Degrees##toClose", &closeDegreesToRotate);
    ImGui::InputFloat("Degrees/s##toClose", &closeDegreesPerSecond);
    ImGui::InputFloat3("Rotation Axis##toClose", glm::value_ptr(closeAxis));

    ImGui::RadioButton("Open", (int*)&doorState, (int)DoorState::OPEN);
    ImGui::RadioButton("Closed", (int*)&doorState, (int)DoorState::CLOSED);

    if (ImGui::Button("Add Door Component")) {
      const auto before = captureSceneSnapshot();
      auto open =
        RotateMovement{ openDegreesToRotate, openDegreesPerSecond, openAxis };
      auto close = RotateMovement{ closeDegreesToRotate,
                                   closeDegreesPerSecond,
                                   closeAxis };
      registry->emplace_or_replace<Door>(entity, open, close, doorState);
      pushSceneStructureCommand("Add Door Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == KEY_TYPE) {
    static float turnDegreesToRotate = 0;
    static float turnDegreesPerSecond = 0;
    static float unturnDegreesToRotate = 0;
    static float unturnDegreesPerSecond = 0;
    static glm::vec3 turnAxis = glm::vec3(0.0f);
    static glm::vec3 unturnAxis = glm::vec3(0.0f);
    static TurnState turnState;
    static int lockable = 0;

    ImGui::InputInt("Lockable entity ID", &lockable);

    ImGui::Text("Turn RotateMovement");
    ImGui::InputFloat("Degrees##toTurn", &turnDegreesToRotate);
    ImGui::InputFloat("Degrees/s##toTurn", &turnDegreesPerSecond);
    ImGui::InputFloat3("Rotation Axis##toTurn", glm::value_ptr(turnAxis));

    ImGui::Text("Unturnd RotateMovement");
    ImGui::InputFloat("Degrees##toUnturn", &unturnDegreesToRotate);
    ImGui::InputFloat("Degrees/s##toUnturn", &unturnDegreesPerSecond);
    ImGui::InputFloat3("Rotation Axis##toUnturn", glm::value_ptr(unturnAxis));

    ImGui::RadioButton("Turned", (int*)&turnState, (int)TurnState::TURNED);
    ImGui::RadioButton("Unturned", (int*)&turnState, (int)TurnState::UNTURNED);

    if (ImGui::Button("Add Turn Component")) {
      const auto before = captureSceneSnapshot();
      auto turn =
        RotateMovement{ turnDegreesToRotate, turnDegreesPerSecond, turnAxis };
      auto unturn = RotateMovement{ unturnDegreesToRotate,
                                    unturnDegreesPerSecond,
                                    unturnAxis };
      registry->emplace_or_replace<Key>(entity, lockable, turnState, turn, unturn);
      pushSceneStructureCommand("Add Key Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == LOCK_TYPE) {
    static glm::vec3 lockPosition = glm::vec3(0.0f);
    static glm::vec3 lockTolerance = glm::vec3(0.0f);
    static LockState lockState;

    ImGui::InputFloat3("Position", (float*)&lockPosition);
    ImGui::InputFloat3("Tolerance", (float*)&lockTolerance);

    ImGui::RadioButton("Locked", (int*)&lockState, (int)LockState::LOCKED);
    ImGui::RadioButton("Unlocked", (int*)&lockState, (int)LockState::UNLOCKED);

    if (ImGui::Button("Add Lock Component")) {
      const auto before = captureSceneSnapshot();
      registry->emplace_or_replace<Lock>(entity, lockPosition, lockTolerance, lockState);
      pushSceneStructureCommand("Add Lock Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == PARENT_TYPE) {
    static vector<int> childrenIds;
    for (int i = 0; i < childrenIds.size(); i++) {
      ImGui::InputInt(("Children ID##" + std::to_string(i)).c_str(),
                      &childrenIds[i]);
    }
    if (ImGui::Button("+ Add Another Child")) {
      childrenIds.push_back(0);
    }
    if (childrenIds.size() > 0 && ImGui::Button("+ Remove Child")) {
      childrenIds.pop_back();
    }
    if (ImGui::Button("Add Parent Component")) {
      const auto before = captureSceneSnapshot();
      registry->emplace_or_replace<Parent>(entity, childrenIds);
      childrenIds = vector<int>();
      pushSceneStructureCommand("Add Parent Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == SCRIPTABLE_TYPE) {
    static ScriptLanguage scriptLanguage;
    ImGui::RadioButton("C++", (int*)&scriptLanguage, (int)CPP);
    ImGui::RadioButton("Javascript", (int*)&scriptLanguage, (int)JAVASCRIPT);
    ImGui::RadioButton("Python", (int*)&scriptLanguage, (int)PYTHON);

    if (ImGui::Button("Add Scriptable Component")) {
      const auto before = captureSceneSnapshot();
      if (auto* script = registry->try_get<Scriptable>(entity)) {
        script->language = scriptLanguage;
      } else {
        registry->emplace<Scriptable>(entity, "", scriptLanguage);
      }
      if (registry->all_of<Model, Positionable>(entity)) {
        systems::emplaceBoundingSphere(registry, entity);
      }
      pushSceneStructureCommand("Add Scriptable Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == TRANSLATE_MOVEMENT_TYPE) {
    static glm::vec3 translateDelta(0.0f);
    static float unitsPerSecond = 0.0f;

    ImGui::InputFloat3("Translation Delta", glm::value_ptr(translateDelta));
    ImGui::InputFloat("Units/s", &unitsPerSecond);

    if (ImGui::Button("Add TranslateMovement Component")) {
      const auto before = captureSceneSnapshot();
      registry->emplace_or_replace<TranslateMovement>(
        entity, translateDelta, unitsPerSecond);
      pushSceneStructureCommand("Add TranslateMovement Component", before);
      showAddComponentPanel = false;
    }
  } else if (selectedComponentType == BOOTABLE_TYPE) {
    static char cmd[128] = "";
    static char args[128] = "";
    static char name[128] = "";
    static int killOnExit;
    static int transparent = 0;
    static int bootOnStartup = 1;
    static int xy[2];
    ImGui::InputText("Command##NewBootable", cmd, IM_ARRAYSIZE(cmd));
    ImGui::InputText("Args##NewBootable", args, IM_ARRAYSIZE(args));
    ImGui::InputText("Name##NewBootable", name, IM_ARRAYSIZE(name));
    ImGui::InputInt2("XY:", xy);
    ImGui::Text("Kill on exit:");
    ImGui::RadioButton("True##KillOnExit", &killOnExit, 1);
    ImGui::RadioButton("False##KillOnExit", &killOnExit, 0);
    ImGui::Text("Transparent:");
    ImGui::RadioButton("True##Transparent", &transparent, 1);
    ImGui::RadioButton("False##Transparent", &transparent, 0);
    ImGui::Text("Boot on startup:");
    ImGui::RadioButton("True##BootOnStartup", &bootOnStartup, 1);
    ImGui::RadioButton("False##BootOnStartup", &bootOnStartup, 0);

    if (ImGui::Button("Add Bootable Component")) {
      const auto before = captureSceneSnapshot();
      std::string strName = name;
      optional<std::string> optname;
      if (strName.length() > 0) {
        optname = strName;
      }
      registry->emplace_or_replace<Bootable>(entity,
                                  cmd,
                                  args,
                                  killOnExit == 1 ? true : false,
                                  nullopt,
                                  transparent == 1 ? true : false,
                                  optname,
                                  bootOnStartup);
      pushSceneStructureCommand("Add Bootable Component", before);
      showAddComponentPanel = false;
    }
  }
}

function<string(string)>
makeLabeler(entt::entity entity, string component = "")
{
  return [entity, component](string name) -> string {
    stringstream rv;
    rv << name << "##" << to_string((int)entity) << "#" << component;
    return rv.str();
  };
}

void
EngineGui::renderComponentPanel(entt::entity entity)
{
  const auto trackFieldEdit = [&](const char* label) {
    if (ImGui::IsItemActivated() &&
        !sceneInspectorEditBefore.has_value()) {
      sceneInspectorEditBefore = captureSceneSnapshot();
    }
    if (ImGui::IsItemDeactivatedAfterEdit() &&
        sceneInspectorEditBefore.has_value()) {
      pushSceneStructureCommand(label, *sceneInspectorEditBefore);
      sceneInspectorEditBefore.reset();
    }
  };

  // Radio buttons write the enum directly, so there is no "deactivated after
  // edit" signal to hook. Capture the before-state lazily when the user clicks
  // inside the Inspector, then let the widget report whether it changed.
  std::optional<std::vector<SceneEntitySnapshot>> enumEditBefore;
  const bool enumKeyboardActivate =
    ImGui::IsKeyPressed(ImGuiKey_Space, false) ||
    ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
    ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
  if ((ImGui::IsWindowHovered(
         ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
       ImGui::IsMouseClicked(ImGuiMouseButton_Left)) ||
      enumKeyboardActivate) {
    enumEditBefore = captureSceneSnapshot();
  }
  const auto pushEnumEdit = [&](const char* label) {
    if (!enumEditBefore.has_value()) {
      return;
    }
    pushSceneStructureCommand(label, *enumEditBefore);
    enumEditBefore.reset();
  };
  const auto enumRadio = [&](const char* label,
                             int* value,
                             int target,
                             const char* command) {
    const int previous = *value;
    if (ImGui::RadioButton(label, value, target) && previous != *value) {
      pushEnumEdit(command);
    }
  };

  if (registry->any_of<Light>(entity)) {
    auto& light = registry->get<Light>(entity);
    ImGui::Text("Light Component:");
    ImGui::BeginGroup();
    ImGui::ColorEdit3(("Color##" + to_string((int)entity)).c_str(),
                      (float*)&light.color);
    trackFieldEdit("Edit Light Color");
    if (ImGui::Button(
          ("Delete Component##Light" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Light>(entity);
      pushSceneStructureCommand("Delete Light Component", before);
    }
    ImGui::EndGroup();
    ImGui::Spacing();
  }
  if (registry->any_of<Positionable>(entity)) {
    auto& positionable = registry->get<Positionable>(entity);

    auto copiedPos = positionable.pos;
    auto copiedOrigin = positionable.origin;
    auto copiedRotate = positionable.rotate;
    auto copiedScale = positionable.scale;
    bool deleted = false;

    ImGui::Text("Positioner Component:");
    ImGui::BeginGroup();
    ImGui::InputFloat3(("Position##" + to_string((int)entity)).c_str(),
                       (float*)&positionable.pos);
    trackFieldEdit("Edit Position");
    ImGui::InputFloat3(("Origin##" + to_string((int)entity)).c_str(),
                       (float*)&positionable.origin);
    trackFieldEdit("Edit Origin");
    ImGui::InputFloat3(("Rotation##" + to_string((int)entity)).c_str(),
                       (float*)&positionable.rotate);
    trackFieldEdit("Edit Rotation");
    ImGui::InputFloat(("Scale##" + to_string((int)entity)).c_str(),
                      &positionable.scale);
    trackFieldEdit("Edit Scale");
    if (ImGui::Button(
          ("Delete Component##Positioner" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Positionable>(entity);
      pushSceneStructureCommand("Delete Positionable Component", before);
      deleted = true;
    }
    ImGui::EndGroup();
    ImGui::Spacing();

    if (!deleted &&
        (copiedPos != positionable.pos ||
         positionable.origin != copiedOrigin ||
         copiedScale != positionable.scale ||
         copiedRotate != positionable.rotate)) {
      scenePropagateParentTransform(
        registry, entity, copiedPos, copiedRotate, copiedScale);
      // systems::update(registry, entity);
      positionable.damage();
    }
  }
  if (registry->any_of<Model>(entity)) {
    auto& model = registry->get<Model>(entity);
    ImGui::Text("Model Component:");
    ImGui::BeginGroup();
    // Do not rebuild the text buffer while InputText owns it, or typing is
    // overwritten every frame.
    if (sceneModelPathEntity != entity ||
        !ImGui::IsAnyItemActive()) {
      sceneModelPathEntity = entity;
      std::snprintf(sceneModelPathBuffer,
                    sizeof(sceneModelPathBuffer),
                    "%s",
                    model.path.c_str());
    }
    ImGui::TextUnformatted("Model Path");
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputText(("##model_path" + to_string((int)entity)).c_str(),
                     sceneModelPathBuffer,
                     IM_ARRAYSIZE(sceneModelPathBuffer));
    if (ImGui::Button(
          ("Apply Model Path##" + to_string((int)entity)).c_str(),
          ImVec2(-1.0f, 0.0f))) {
      const std::string oldPath = model.path;
      const std::string node = model.node;
      const std::string newPath = sceneModelPathBuffer;
      if (oldPath != newPath) {
        const auto before = captureSceneSnapshot();
        registry->emplace_or_replace<Model>(entity, newPath, node);
        pushSceneStructureCommand("Change Model Path", before);
      }
    }
    if (ImGui::Button(
          ("Reload Model##" + to_string((int)entity)).c_str(),
          ImVec2(-1.0f, 0.0f))) {
      const std::string path = model.path;
      const std::string node = model.node;
      const auto before = captureSceneSnapshot();
      Model::invalidateCache(path, node);
      registry->emplace_or_replace<Model>(entity, path, node);
      pushSceneStructureCommand("Reload Model", before);
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Re-read the model file from disk (after re-export).");
    }
    if (ImGui::Button(
          ("Delete Component##Model" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Model>(entity);
      pushSceneStructureCommand("Delete Model Component", before);
    }
    ImGui::EndGroup();
    ImGui::Spacing();
  }
  if (registry->any_of<RotateMovement>(entity)) {
    // not a reference, because I'm just displaying text
    auto rotateMovement = registry->get<RotateMovement>(entity);
    ImGui::Text("RotateMovement Component");
    ImGui::Text("Degrees: %f", rotateMovement.degrees);
    ImGui::Text("Degrees/s: %f", rotateMovement.degreesPerSecond);
    auto axis = rotateMovement.axis;
    ImGui::Text("Axis: (%f, %f, %f)", axis.x, axis.y, axis.z);
    if (ImGui::Button(
          ("Delete Component##RotateMovement" + to_string((int)entity))
            .c_str())) {
      const auto before = captureSceneSnapshot();
      registry->remove<RotateMovement>(entity);
      pushSceneStructureCommand("Delete RotateMovement Component", before);
    }
    ImGui::Spacing();
  }
  if (registry->any_of<TranslateMovement>(entity)) {
    // not a reference, because I'm just displaying text
    auto translateMovement = registry->get<TranslateMovement>(entity);

    ImGui::Text("TranslateMovement Component");
    ImGui::Text("Delta: (%.2f, %.2f, %.2f)",
                translateMovement.delta.x,
                translateMovement.delta.y,
                translateMovement.delta.z);
    ImGui::Text("Units/s: %.2f", translateMovement.unitsPerSecond);

    if (ImGui::Button(
          ("Delete Component##TranslateMovement" + to_string((int)entity))
            .c_str())) {
      const auto before = captureSceneSnapshot();
      registry->remove<TranslateMovement>(entity);
      pushSceneStructureCommand("Delete TranslateMovement Component", before);
    }

    ImGui::Spacing();
  }
  if (registry->any_of<Door>(entity)) {
    auto& door = registry->get<Door>(entity);

    ImGui::Text("Door Component");
    ImGui::Text("Open RotateMovement");
    ImGui::InputDouble(("Degrees##toOpen" + to_string((int)entity)).c_str(),
                       &door.openMovement.degrees);
    trackFieldEdit("Edit Door Open Degrees");
    ImGui::InputDouble(("Degrees/s##toOpen" + to_string((int)entity)).c_str(),
                       &door.openMovement.degreesPerSecond);
    trackFieldEdit("Edit Door Open Speed");
    ImGui::InputFloat3(
      ("Rotation Axis##toOpen" + to_string((int)entity)).c_str(),
      glm::value_ptr(door.openMovement.axis));
    trackFieldEdit("Edit Door Open Axis");

    ImGui::Text("Close RotateMovement");
    ImGui::InputDouble(("Degrees##toClose" + to_string((int)entity)).c_str(),
                       &door.closeMovement.degrees);
    trackFieldEdit("Edit Door Close Degrees");
    ImGui::InputDouble(("Degrees/s##toClose" + to_string((int)entity)).c_str(),
                       &door.closeMovement.degreesPerSecond);
    trackFieldEdit("Edit Door Close Speed");
    ImGui::InputFloat3(
      ("Rotation Axis##toClose" + to_string((int)entity)).c_str(),
      glm::value_ptr(door.closeMovement.axis));
    trackFieldEdit("Edit Door Close Axis");

    enumRadio(("Open" + to_string((int)entity)).c_str(),
              (int*)&door.state,
              (int)DoorState::OPEN,
              "Edit Door State");
    enumRadio(("Closed" + to_string((int)entity)).c_str(),
              (int*)&door.state,
              (int)DoorState::CLOSED,
              "Edit Door State");

    if (ImGui::Button(("Open Door##" + to_string((int)entity)).c_str())) {
      systems::openDoor(registry, entity);
      pushEnumEdit("Open Door");
    }
    if (ImGui::Button(("Close Door##" + to_string((int)entity)).c_str())) {
      systems::closeDoor(registry, entity);
      pushEnumEdit("Close Door");
    }
    if (ImGui::Button(
          ("Delete Component##Door" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Door>(entity);
      pushSceneStructureCommand("Delete Door Component", before);
    }
    ImGui::Spacing();
  }
  if (registry->any_of<Key>(entity)) {
    auto& key = registry->get<Key>(entity);

    ImGui::Text("Key Component");
    ImGui::InputInt(("Lockable##" + to_string((int)entity)).c_str(),
                    &key.lockable);
    trackFieldEdit("Edit Key Lockable");
    ImGui::Text("Open RotateMovement##Key");
    ImGui::InputDouble(("Degrees##toTurn" + to_string((int)entity)).c_str(),
                       &key.turnMovement.degrees);
    trackFieldEdit("Edit Key Turn Degrees");
    ImGui::InputDouble(("Degrees/s##toTurn" + to_string((int)entity)).c_str(),
                       &key.turnMovement.degreesPerSecond);
    trackFieldEdit("Edit Key Turn Speed");
    ImGui::InputFloat3(
      ("Rotation Axis##toTurn" + to_string((int)entity)).c_str(),
      glm::value_ptr(key.turnMovement.axis));
    trackFieldEdit("Edit Key Turn Axis");

    ImGui::Text("Close RotateMovement");
    ImGui::InputDouble(("Degrees##toUnturn" + to_string((int)entity)).c_str(),
                       &key.unturnMovement.degrees);
    trackFieldEdit("Edit Key Unturn Degrees");
    ImGui::InputDouble(("Degrees/s##toUnturn" + to_string((int)entity)).c_str(),
                       &key.unturnMovement.degreesPerSecond);
    trackFieldEdit("Edit Key Unturn Speed");
    ImGui::InputFloat3(
      ("Rotation Axis##toUnturn" + to_string((int)entity)).c_str(),
      glm::value_ptr(key.unturnMovement.axis));
    trackFieldEdit("Edit Key Unturn Axis");

    enumRadio(("Turned##" + to_string((int)entity)).c_str(),
              (int*)&key.state,
              (int)TurnState::TURNED,
              "Edit Key State");
    enumRadio(("Unturned##" + to_string((int)entity)).c_str(),
              (int*)&key.state,
              (int)TurnState::UNTURNED,
              "Edit Key State");

    if (ImGui::Button(("Turn Key##" + to_string((int)entity)).c_str())) {
      systems::turnKey(registry, entity);
      pushEnumEdit("Turn Key");
    }
    if (ImGui::Button(("Unturn Key##" + to_string((int)entity)).c_str())) {
      systems::unturnKey(registry, entity);
      pushEnumEdit("Unturn Key");
    }
    if (ImGui::Button(
          ("Delete Component##Key" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Key>(entity);
      pushSceneStructureCommand("Delete Key Component", before);
    }
    ImGui::Spacing();
  }
  if (registry->any_of<Lock>(entity)) {
    auto& lock = registry->get<Lock>(entity);

    ImGui::Text("Positioner Component:");
    ImGui::BeginGroup();
    ImGui::InputFloat3(("Position##Lock" + to_string((int)entity)).c_str(),
                       (float*)&lock.position);
    trackFieldEdit("Edit Lock Position");
    ImGui::InputFloat3(("Tolerance##Lock" + to_string((int)entity)).c_str(),
                       (float*)&lock.tolerance);
    trackFieldEdit("Edit Lock Tolerance");
    enumRadio(("Locked##" + to_string((int)entity)).c_str(),
              (int*)&lock.state,
              (int)LockState::LOCKED,
              "Edit Lock State");
    enumRadio(("Unlocked##" + to_string((int)entity)).c_str(),
              (int*)&lock.state,
              (int)LockState::UNLOCKED,
              "Edit Lock State");
    if (ImGui::Button(("Lock##" + to_string((int)entity)).c_str())) {
      // lock
    }
    if (ImGui::Button(("Unlock##" + to_string((int)entity)).c_str())) {
      // unlock
    }

    if (ImGui::Button(
          ("Delete Component##Lock" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Lock>(entity);
      pushSceneStructureCommand("Delete Lock Component", before);
    }
    ImGui::EndGroup();
    ImGui::Spacing();
  }
  if (registry->any_of<Parent>(entity)) {
    auto& parent = registry->get<Parent>(entity);
    ImGui::Text("Parent Component:");
    for (int i = 0; i < parent.childrenIds.size(); i++) {
      ImGui::InputInt(
        ("Child Id##" + to_string(i) + to_string((int)entity)).c_str(),
        &parent.childrenIds[i]);
    trackFieldEdit("Edit Parent Child");
    }
    if (!parent.childrenIds.empty() &&
        ImGui::Button(("- Remove Child##" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      parent.childrenIds.pop_back();
      pushSceneStructureCommand("Remove Parent Child", before);
    }
    if (ImGui::Button(("+ Add Child##" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      parent.childrenIds.push_back(0);
      pushSceneStructureCommand("Add Parent Child", before);
    }
    if (ImGui::Button(
          ("Delete Component##Parent" + to_string((int)entity)).c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Parent>(entity);
      pushSceneStructureCommand("Delete Parent Component", before);
    }
    ImGui::Spacing();
  }
  if (registry->any_of<Scriptable>(entity)) {
    ImGui::Text("Scriptable Component:");
    auto& scriptable = registry->get<Scriptable>(entity);

    auto label = makeLabeler(entity);

    enumRadio(label("C++").c_str(),
              (int*)&scriptable.language,
              (int)CPP,
              "Edit Script Language");
    enumRadio(label("Javascript").c_str(),
              (int*)&scriptable.language,
              (int)JAVASCRIPT,
              "Edit Script Language");
    enumRadio(label("Python").c_str(),
              (int*)&scriptable.language,
              (int)PYTHON,
              "Edit Script Language");
    if (ImGui::Button(label("Edit Script").c_str())) {
      systems::editScript(registry, entity);
    }
    if (ImGui::Button(label("Delete Component##Scriptable").c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Scriptable>(entity);
      pushSceneStructureCommand("Delete Scriptable Component", before);
    }
    ImGui::Spacing();
  }

  if (registry->any_of<BoundingSphere>(entity)) {
    ImGui::Text("Bounding Sphere Component:");
    auto boundingSphere = registry->get<BoundingSphere>(entity);

    auto label = makeLabeler(entity);
    ImGui::Text("Center: (%f, %f, %f)",
                boundingSphere.center.x,
                boundingSphere.center.y,
                boundingSphere.center.z);
    ImGui::Text("Radius: %f", boundingSphere.radius);
    ImGui::Spacing();
  }

  if (registry->any_of<Bootable>(entity)) {
    ImGui::Text("Bootable Component:");
    auto& bootable = registry->get<Bootable>(entity);
    auto label = makeLabeler(entity, "Bootable");

    char cmd[1024] = {};
    std::snprintf(cmd, sizeof(cmd), "%s", bootable.cmd.c_str());

    char args[1024] = {};
    std::snprintf(args, sizeof(args), "%s", bootable.args.c_str());

    char name[1024] = {};
    if (bootable.name.has_value()) {
      std::snprintf(name, sizeof(name), "%s", bootable.name.value().c_str());
    }

    int killOnExit = bootable.killOnExit ? 1 : 0;
    int transparent = bootable.transparent ? 1 : 0;
    int bootOnStartup = bootable.bootOnStartup ? 1 : 0;
    int width = bootable.getWidth();
    int height = bootable.getHeight();
    int oldWidth = width;
    int oldHeight = height;
    int xy[2];
    xy[0] = bootable.x;
    xy[1] = bootable.y;
    int oldX = xy[0];
    int oldY = xy[1];

    ImGui::InputText(label("Command").c_str(), cmd, IM_ARRAYSIZE(cmd));
    trackFieldEdit("Edit Bootable Command");
    ImGui::InputText(label("Args").c_str(), args, IM_ARRAYSIZE(args));
    trackFieldEdit("Edit Bootable Args");
    ImGui::InputText(label("Name").c_str(), name, IM_ARRAYSIZE(name));
    trackFieldEdit("Edit Bootable Name");
    ImGui::InputInt(label("Width").c_str(), &width);
    trackFieldEdit("Edit Bootable Width");
    ImGui::InputInt(label("Height").c_str(), &height);
    trackFieldEdit("Edit Bootable Height");
    ImGui::InputInt2(label("X,Y").c_str(), xy);
    trackFieldEdit("Edit Bootable Position");
    // Bootable flags are local copies written back after all widgets; defer the
    // Undo command until the component actually changes.
    const char* pendingBootableEnum = nullptr;
    const auto bootableRadio = [&](const char* labelText,
                                   int* value,
                                   int target,
                                   const char* command) {
      const int previous = *value;
      if (ImGui::RadioButton(labelText, value, target) && previous != *value) {
        pendingBootableEnum = command;
      }
    };
    ImGui::Text("Kill on Exit:");
    bootableRadio(label("True##KillOnExit").c_str(),
                  &killOnExit,
                  1,
                  "Edit Bootable Flags");
    bootableRadio(label("False##KillOnExit").c_str(),
                  &killOnExit,
                  0,
                  "Edit Bootable Flags");
    if (bootable.pid.has_value()) {
      ImGui::Text("PID: %d", bootable.pid.value());
    } else {
      ImGui::Text("PID: N/A");
    }
    ImGui::Text("Transparent:");
    bootableRadio(label("True##Transparent").c_str(),
                  &transparent,
                  1,
                  "Edit Bootable Flags");
    bootableRadio(label("False##Transparent").c_str(),
                  &transparent,
                  0,
                  "Edit Bootable Flags");
    ImGui::Text("Boot on Startup");
    bootableRadio(label("True##BootOnStartup").c_str(),
                  &bootOnStartup,
                  1,
                  "Edit Bootable Flags");
    bootableRadio(label("False##BootOnStartup").c_str(),
                  &bootOnStartup,
                  0,
                  "Edit Bootable Flags");
    bool deleted = false;
    if (ImGui::Button(label("Delete Component##Bootable").c_str())) {
      const auto before = captureSceneSnapshot();
      registry->removePersistent<Bootable>(entity);
      pushSceneStructureCommand("Delete Bootable Component", before);
      deleted = true;
    }
    ImGui::Spacing();

    if (!deleted) {
      bootable.cmd = cmd;
      bootable.args = args;
      if (string(name) != "") {
        bootable.name = name;
      } else {
        bootable.name = nullopt;
      }
      bootable.killOnExit = killOnExit == 1 ? true : false;
      bootable.transparent = transparent == 1 ? true : false;
      bootable.bootOnStartup = bootOnStartup == 1 ? true : false;
      if (oldWidth != width || oldHeight != height || oldX != xy[0] ||
          oldY != xy[1]) {
        bootable.x = xy[0];
        bootable.y = xy[1];
        systems::resizeBootable(registry, entity, width, height);
      }
    }
    if (!deleted && pendingBootableEnum != nullptr) {
      pushEnumEdit(pendingBootableEnum);
    }
  }
}

shared_ptr<LoggerVector>
EngineGui::getLoggerVector()
{
  return loggerVector;
}
