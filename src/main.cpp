// SkiaImGuiStudio — Skia + ImGui + GLFW demo
//
// 架构:
//   - GLFW 仅负责窗口与 OpenGL 上下文, 供 ImGui 渲染 UI 使用
//   - Skia 使用 CPU 光栅表面 (SkSurfaces::Raster) 绘制所有图形
//   - 每帧把 Skia 的位图上传到一张 GL 纹理, 交给 ImGui::Image 显示
//   - ImGui 提供工具选择、颜色/线宽、鼠标交互、导出触发
//   - PNG / SVG / PDF 导出全部通过 Skia 完成, 与屏幕渲染共用同一份
//     shape 列表, 保证 "所见即所导出"

#define GL_SILENCE_DEPRECATION
#if defined(__APPLE__)
#  define GLFW_INCLUDE_GLCOREARB
#endif
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"
#include "include/core/SkStream.h"
#include "include/core/SkString.h"
#include "include/core/SkSurface.h"
#include "include/docs/SkPDFDocument.h"
#include "include/docs/SkPDFJpegHelpers.h"
#include "include/encode/SkPngEncoder.h"
#include "include/svg/SkSVGCanvas.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// 数据模型
// ---------------------------------------------------------------------------

enum class Tool {
    Select,
    Line,
    Rect,
    Ellipse,
    Polygon,
    FreeDraw,
};

struct Shape {
    Tool                 type;
    std::vector<SkPoint> pts;
    SkColor4f            stroke_color;
    SkColor4f            fill_color;
    float                stroke_width = 3.0f;
    bool                 filled       = false;
};

// ---------------------------------------------------------------------------
// Skia 绘制: draw_shape / render_scene 同时给屏幕预览、SVG、PDF 使用
// ---------------------------------------------------------------------------

static void draw_shape(SkCanvas* canvas, const Shape& s) {
    if (s.pts.empty()) return;

    SkPaint stroke;
    stroke.setAntiAlias(true);
    stroke.setStyle(SkPaint::kStroke_Style);
    stroke.setColor4f(s.stroke_color);
    stroke.setStrokeWidth(s.stroke_width);
    stroke.setStrokeJoin(SkPaint::kRound_Join);
    stroke.setStrokeCap(SkPaint::kRound_Cap);

    SkPaint fill;
    fill.setAntiAlias(true);
    fill.setStyle(SkPaint::kFill_Style);
    fill.setColor4f(s.fill_color);

    auto bbox = [&]() {
        return SkRect::MakeLTRB(std::min(s.pts[0].fX, s.pts[1].fX),
                                std::min(s.pts[0].fY, s.pts[1].fY),
                                std::max(s.pts[0].fX, s.pts[1].fX),
                                std::max(s.pts[0].fY, s.pts[1].fY));
    };

    switch (s.type) {
    case Tool::Line:
        if (s.pts.size() >= 2) {
            canvas->drawLine(s.pts[0], s.pts[1], stroke);
        }
        break;
    case Tool::Rect:
        if (s.pts.size() >= 2) {
            SkRect r = bbox();
            if (s.filled) canvas->drawRect(r, fill);
            canvas->drawRect(r, stroke);
        }
        break;
    case Tool::Ellipse:
        if (s.pts.size() >= 2) {
            SkRect r = bbox();
            if (s.filled) canvas->drawOval(r, fill);
            canvas->drawOval(r, stroke);
        }
        break;
    case Tool::Polygon:
        if (s.pts.size() >= 2) {
            SkPathBuilder pb;
            pb.moveTo(s.pts[0]);
            for (size_t i = 1; i < s.pts.size(); ++i) pb.lineTo(s.pts[i]);
            if (s.pts.size() >= 3) pb.close();
            SkPath p = pb.detach();
            if (s.filled) canvas->drawPath(p, fill);
            canvas->drawPath(p, stroke);
        }
        break;
    case Tool::FreeDraw:
        if (s.pts.size() >= 2) {
            SkPathBuilder pb;
            pb.moveTo(s.pts[0]);
            for (size_t i = 1; i < s.pts.size(); ++i) pb.lineTo(s.pts[i]);
            canvas->drawPath(pb.detach(), stroke);
        }
        break;
    case Tool::Select:
        break;
    }
}

static void render_scene(SkCanvas* canvas, int w, int h,
                         const std::vector<Shape>& shapes,
                         const Shape* preview,
                         bool with_grid = true) {
    canvas->clear(SK_ColorWHITE);

    if (with_grid) {
        SkPaint grid;
        grid.setAntiAlias(false);
        grid.setColor(SkColorSetARGB(255, 232, 232, 236));
        grid.setStrokeWidth(1);
        const int step = 40;
        for (int x = step; x < w; x += step)
            canvas->drawLine((SkScalar)x, 0, (SkScalar)x, (SkScalar)h, grid);
        for (int y = step; y < h; y += step)
            canvas->drawLine(0, (SkScalar)y, (SkScalar)w, (SkScalar)y, grid);
    }

    for (const auto& s : shapes) draw_shape(canvas, s);
    if (preview) draw_shape(canvas, *preview);
}

// ---------------------------------------------------------------------------
// 导出: 复用 render_scene, 让 Skia 把 shape 列表写到 png/svg/pdf
// ---------------------------------------------------------------------------

static bool export_png(const char* path, SkSurface* surface) {
    SkPixmap pm;
    if (!surface->peekPixels(&pm)) return false;
    SkFILEWStream stream(path);
    if (!stream.isValid()) return false;
    return SkPngEncoder::Encode(&stream, pm, SkPngEncoder::Options());
}

static bool export_svg(const char* path, int w, int h,
                       const std::vector<Shape>& shapes) {
    SkFILEWStream stream(path);
    if (!stream.isValid()) return false;
    SkSVGCanvas::Options opts;
    auto canvas = SkSVGCanvas::Make(SkRect::MakeIWH(w, h), &stream, opts);
    if (!canvas) return false;
    render_scene(canvas.get(), w, h, shapes, nullptr, /*grid*/ false);
    return true;
}

static bool export_pdf(const char* path, int w, int h,
                       const std::vector<Shape>& shapes) {
    SkFILEWStream stream(path);
    if (!stream.isValid()) return false;
    // 新版 Skia 要求 PDF 后端配备 JPEG 编解码回调 (用来内嵌 JPEG 图像),
    // 即便本 demo 目前不含图像资源也必须提供, 否则 SkPDF::MakeDocument
    // 里会触发 fatal error.
    SkPDF::Metadata meta = SkPDF::JPEG::MetadataWithCallbacks();
    meta.fTitle = SkString("SkiaImGuiStudio drawing");
    auto doc = SkPDF::MakeDocument(&stream, meta);
    if (!doc) return false;
    SkCanvas* c = doc->beginPage(SkIntToScalar(w), SkIntToScalar(h));
    render_scene(c, w, h, shapes, nullptr, /*grid*/ false);
    doc->endPage();
    doc->close();
    return true;
}

// 返回 <项目根>/saved/<name>, 并保证 saved/ 目录存在.
// PROJECT_ROOT_DIR 由 CMake 通过 target_compile_definitions 注入,
// 值等于 CMAKE_SOURCE_DIR (即含顶层 CMakeLists.txt 的目录).
static std::string save_path(const char* name) {
    std::filesystem::path dir = std::filesystem::path(PROJECT_ROOT_DIR) / "saved";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / name).string();
}

// ---------------------------------------------------------------------------
// Skia CPU surface -> GL texture (供 ImGui::Image 显示)
// ---------------------------------------------------------------------------

struct CanvasBuffer {
    sk_sp<SkSurface> surface;
    GLuint           tex = 0;
    int              w   = 0;
    int              h   = 0;
};

static void resize_canvas_buffer(CanvasBuffer& buf, int w, int h) {
    if (buf.w == w && buf.h == h && buf.surface) return;
    buf.w = w;
    buf.h = h;
    SkImageInfo info = SkImageInfo::Make(w, h, kRGBA_8888_SkColorType,
                                         kPremul_SkAlphaType);
    buf.surface = SkSurfaces::Raster(info);
    if (buf.tex == 0) glGenTextures(1, &buf.tex);
    glBindTexture(GL_TEXTURE_2D, buf.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S,     GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T,     GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
}

static void upload_canvas(const CanvasBuffer& buf) {
    SkPixmap pm;
    if (!buf.surface || !buf.surface->peekPixels(&pm)) return;
    glBindTexture(GL_TEXTURE_2D, buf.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)(pm.rowBytes() / 4));
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, buf.w, buf.h,
                    GL_RGBA, GL_UNSIGNED_BYTE, pm.addr());
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

// ---------------------------------------------------------------------------
// UI state
// ---------------------------------------------------------------------------

struct UiState {
    Tool               tool         = Tool::Rect;
    SkColor4f          stroke_color = {0.10f, 0.35f, 0.85f, 1.0f};
    SkColor4f          fill_color   = {0.60f, 0.80f, 1.00f, 0.5f};
    float              stroke_width = 3.0f;
    bool               filled       = false;
    bool               show_grid    = true;

    std::vector<Shape> shapes;
    Shape              inprog;
    bool               inprog_active = false;

    std::string        status;
};

static Shape new_inprog(const UiState& st) {
    Shape s;
    s.type         = st.tool;
    s.stroke_color = st.stroke_color;
    s.fill_color   = st.fill_color;
    s.stroke_width = st.stroke_width;
    s.filled       = st.filled;
    return s;
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

int main(int, char**) {
    if (!glfwInit()) {
        std::fprintf(stderr, "glfwInit failed\n");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE,        GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);

    GLFWwindow* window = glfwCreateWindow(1280, 800,
                                          "SkiaImGuiStudio", nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "glfwCreateWindow failed\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 150");

    UiState      ui;
    CanvasBuffer buf;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // -- Menu bar -------------------------------------------------------
        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Export PNG")) {
                    auto path = save_path("out.png");
                    ui.status = (buf.surface &&
                                 export_png(path.c_str(), buf.surface.get()))
                                ? ("Saved: " + path)
                                : "PNG export failed";
                }
                if (ImGui::MenuItem("Export SVG")) {
                    auto path = save_path("out.svg");
                    ui.status = export_svg(path.c_str(), buf.w, buf.h, ui.shapes)
                                ? ("Saved: " + path)
                                : "SVG export failed";
                }
                if (ImGui::MenuItem("Export PDF")) {
                    auto path = save_path("out.pdf");
                    ui.status = export_pdf(path.c_str(), buf.w, buf.h, ui.shapes)
                                ? ("Saved: " + path)
                                : "PDF export failed";
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Quit"))
                    glfwSetWindowShouldClose(window, 1);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit")) {
                if (ImGui::MenuItem("Undo", "Ctrl+Z",
                                    false, !ui.shapes.empty())) {
                    ui.shapes.pop_back();
                }
                if (ImGui::MenuItem("Clear")) {
                    ui.shapes.clear();
                    ui.inprog_active = false;
                }
                ImGui::EndMenu();
            }
            if (!ui.status.empty()) {
                ImGui::TextDisabled("  |  %s", ui.status.c_str());
            }
            ImGui::EndMainMenuBar();
        }

        // Ctrl+Z 快捷键
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false) &&
            (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper) &&
            !ui.shapes.empty()) {
            ui.shapes.pop_back();
        }

        // -- 铺满剩余区域的根窗口 -------------------------------------------
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##root", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize   | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar();

        // -- 左侧工具面板 ---------------------------------------------------
        ImGui::BeginChild("##tools", ImVec2(220, 0), true);
        ImGui::TextUnformatted("Tools");
        ImGui::Separator();

        auto tool_button = [&](const char* label, Tool t) {
            bool selected = (ui.tool == t);
            if (selected)
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImVec4(0.25f, 0.55f, 0.85f, 1.0f));
            if (ImGui::Button(label, ImVec2(-FLT_MIN, 0))) {
                ui.tool = t;
                ui.inprog_active = false;
            }
            if (selected) ImGui::PopStyleColor();
        };
        tool_button("Select",    Tool::Select);
        tool_button("Line",      Tool::Line);
        tool_button("Rectangle", Tool::Rect);
        tool_button("Ellipse",   Tool::Ellipse);
        tool_button("Polygon",   Tool::Polygon);
        tool_button("Freehand",  Tool::FreeDraw);

        ImGui::Dummy(ImVec2(0, 8));
        ImGui::TextUnformatted("Style");
        ImGui::Separator();
        ImGui::ColorEdit4("Stroke", &ui.stroke_color.fR,
                          ImGuiColorEditFlags_NoInputs |
                          ImGuiColorEditFlags_AlphaBar);
        ImGui::ColorEdit4("Fill", &ui.fill_color.fR,
                          ImGuiColorEditFlags_NoInputs |
                          ImGuiColorEditFlags_AlphaBar);
        ImGui::SliderFloat("Width", &ui.stroke_width, 1.0f, 20.0f, "%.1f px");
        ImGui::Checkbox("Filled",    &ui.filled);
        ImGui::Checkbox("Show grid", &ui.show_grid);

        ImGui::Dummy(ImVec2(0, 8));
        ImGui::Separator();
        ImGui::Text("Shapes: %zu", ui.shapes.size());
        if (ui.tool == Tool::Polygon) {
            if (ui.inprog_active)
                ImGui::TextDisabled("R-click / Enter: finish\nEsc: cancel");
            else
                ImGui::TextDisabled("Left-click to add vertices");
        } else if (ui.tool == Tool::FreeDraw) {
            ImGui::TextDisabled("Hold left button to draw");
        } else if (ui.tool != Tool::Select) {
            ImGui::TextDisabled("Drag to draw");
        }
        ImGui::EndChild();

        ImGui::SameLine();

        // -- 中央画布 -------------------------------------------------------
        ImGui::BeginChild("##canvas", ImVec2(0, 0), true,
                          ImGuiWindowFlags_NoScrollbar |
                          ImGuiWindowFlags_NoScrollWithMouse);

        ImVec2 avail = ImGui::GetContentRegionAvail();
        int cw = std::max(1, (int)avail.x);
        int ch = std::max(1, (int)avail.y);
        resize_canvas_buffer(buf, cw, ch);

        ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##canvas_hit", ImVec2((float)cw, (float)ch),
                               ImGuiButtonFlags_MouseButtonLeft |
                               ImGuiButtonFlags_MouseButtonRight);
        const bool hovered = ImGui::IsItemHovered();

        ImVec2  mp    = ImGui::GetIO().MousePos;
        SkPoint local = SkPoint::Make(mp.x - origin.x, mp.y - origin.y);

        // -- 鼠标交互 -------------------------------------------------------
        if (ui.tool != Tool::Select) {
            const bool click_l   = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            const bool click_r   = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
            const bool down_l    = ImGui::IsMouseDown(ImGuiMouseButton_Left);
            const bool release_l = ImGui::IsMouseReleased(ImGuiMouseButton_Left);

            switch (ui.tool) {
            case Tool::Line:
            case Tool::Rect:
            case Tool::Ellipse:
                if (click_l) {
                    ui.inprog = new_inprog(ui);
                    ui.inprog.pts = {local, local};
                    ui.inprog_active = true;
                } else if (down_l && ui.inprog_active) {
                    ui.inprog.pts[1] = local;
                } else if (release_l && ui.inprog_active) {
                    if (ui.inprog.pts[0] != ui.inprog.pts[1])
                        ui.shapes.push_back(ui.inprog);
                    ui.inprog_active = false;
                }
                break;

            case Tool::Polygon:
                if (click_l) {
                    if (!ui.inprog_active) {
                        ui.inprog = new_inprog(ui);
                        ui.inprog.pts = {local};
                        ui.inprog_active = true;
                    } else {
                        ui.inprog.pts.push_back(local);
                    }
                }
                if (click_r && ui.inprog_active) {
                    if (ui.inprog.pts.size() >= 2)
                        ui.shapes.push_back(ui.inprog);
                    ui.inprog_active = false;
                }
                break;

            case Tool::FreeDraw:
                if (click_l) {
                    ui.inprog = new_inprog(ui);
                    ui.inprog.pts = {local};
                    ui.inprog_active = true;
                } else if (down_l && ui.inprog_active) {
                    if (SkPoint::Distance(local, ui.inprog.pts.back()) > 1.5f)
                        ui.inprog.pts.push_back(local);
                } else if (release_l && ui.inprog_active) {
                    if (ui.inprog.pts.size() >= 2)
                        ui.shapes.push_back(ui.inprog);
                    ui.inprog_active = false;
                }
                break;

            case Tool::Select:
                break;
            }
        }

        if (ui.inprog_active && ui.tool == Tool::Polygon &&
            ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            if (ui.inprog.pts.size() >= 2) ui.shapes.push_back(ui.inprog);
            ui.inprog_active = false;
        }
        if (ui.inprog_active && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ui.inprog_active = false;
        }

        // -- 构造预览 shape (多边形加一个跟随光标的"橡皮筋"顶点) --------------
        Shape        preview_storage;
        const Shape* preview_ptr = nullptr;
        if (ui.inprog_active) {
            preview_storage = ui.inprog;
            if (ui.tool == Tool::Polygon && hovered)
                preview_storage.pts.push_back(local);
            preview_ptr = &preview_storage;
        }

        // -- Skia 绘制 + 上传纹理 ------------------------------------------
        render_scene(buf.surface->getCanvas(), buf.w, buf.h,
                     ui.shapes, preview_ptr, ui.show_grid);
        upload_canvas(buf);

        // 把纹理画到 canvas 区域 (InvisibleButton 已经占了区域, 用 DrawList
        // 覆盖上去)
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddImage((ImTextureID)(intptr_t)buf.tex,
                     origin,
                     ImVec2(origin.x + (float)cw, origin.y + (float)ch));

        // 多边形正在绘制时, 把已提交顶点画成小圆点作为可视提示
        if (ui.inprog_active && ui.tool == Tool::Polygon) {
            const ImU32 col = IM_COL32(30, 90, 200, 255);
            for (const auto& p : ui.inprog.pts) {
                dl->AddCircleFilled(ImVec2(origin.x + p.fX, origin.y + p.fY),
                                    4.0f, col);
            }
        }

        ImGui::EndChild(); // ##canvas
        ImGui::End();      // ##root

        // -- 提交渲染 -------------------------------------------------------
        int display_w = 0, display_h = 0;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(0.06f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    if (buf.tex) glDeleteTextures(1, &buf.tex);
    buf.surface.reset();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
