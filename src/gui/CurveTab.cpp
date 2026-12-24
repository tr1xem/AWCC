#include "Gui.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

namespace {
// Temperatures drawn.
constexpr int LOW = 20;
constexpr int HIGH = 110;
constexpr float HEIGHT = 250.0F;
constexpr float GRAB_RADIUS = 14.0F;

// Draws a curve and lets the mouse edit it. `dragged` is the point held, -1 for
// none. True if the points changed.
bool curvePlot(const char *id, Curve &curve, std::optional<int> now,
               int &dragged) {
    const ImVec2 size{ImGui::GetContentRegionAvail().x, HEIGHT};
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size,
                           ImGuiButtonFlags_MouseButtonLeft |
                               ImGuiButtonFlags_MouseButtonRight);
    // The plot inside its axis labels.
    const ImVec2 min{corner.x + 38.0F, corner.y + 8.0F};
    const ImVec2 max{corner.x + size.x - 8.0F, corner.y + size.y - 22.0F};
    const auto toScreen = [&](int temperature, int boost) {
        return ImVec2(min.x + (std::clamp(temperature, LOW, HIGH) - LOW) *
                                  (max.x - min.x) / (HIGH - LOW),
                      max.y - boost * (max.y - min.y) / 100.0F);
    };
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const int temperature = static_cast<int>(
        std::lround(LOW + (mouse.x - min.x) * (HIGH - LOW) / (max.x - min.x)));
    const int boost = static_cast<int>(
        std::lround((max.y - mouse.y) * 100.0F / (max.y - min.y)));

    int hit = -1;
    float nearest = GRAB_RADIUS * GRAB_RADIUS;
    for (std::size_t i = 0; i < curve.size(); ++i) {
        const ImVec2 point = toScreen(curve[i].temperature, curve[i].boost);
        const float distance = (point.x - mouse.x) * (point.x - mouse.x) +
                               (point.y - mouse.y) * (point.y - mouse.y);
        if (distance <= nearest) {
            nearest = distance;
            hit = static_cast<int>(i);
        }
    }

    bool changed = false;
    if (ImGui::IsItemHovered()) {
        if (hit >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            changed = removeCurvePoint(curve, hit);
            hit = dragged = -1;
        } else if (hit >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            dragged = hit;
        } else if (hit < 0 &&
                   ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            changed = addCurvePoint(curve, temperature, boost);
        }
    }
    if (dragged >= 0) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const CurvePoint before = curve[dragged];
            // A click without movement must not shift the point.
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0F))
                moveCurvePoint(curve, dragged, temperature, boost);
            changed = changed || before != curve[dragged];
        } else {
            dragged = -1;
        }
    }

    ImDrawList &draw = *ImGui::GetWindowDrawList();
    const ImU32 grid = ImGui::GetColorU32(ImGuiCol_Border);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text, 0.6F);
    const ImU32 accent = ImGui::GetColorU32(ImGuiCol_SliderGrab);
    draw.AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_FrameBg));
    for (int t = LOW + 10; t <= HIGH; t += 10) {
        const float x = toScreen(t, 0).x;
        draw.AddLine({x, min.y}, {x, max.y}, grid);
        if (t % 20 == 0 && t < HIGH)
            draw.AddText({x - 12.0F, max.y + 3.0F}, text,
                         std::format("{}°", t).c_str());
    }
    for (int b = 0; b <= 100; b += 25) {
        const float y = toScreen(LOW, b).y;
        draw.AddLine({min.x, y}, {max.x, y}, grid);
        draw.AddText({corner.x, y - 9.0F}, text, std::format("{}%", b).c_str());
    }
    if (now) {
        const float x = toScreen(*now, 0).x;
        draw.AddLine({x, min.y}, {x, max.y},
                     ImGui::GetColorU32(ImGuiCol_SliderGrabActive), 2.0F);
    }
    ImVec2 previous{min.x, toScreen(LOW, curve.front().boost).y};
    for (const CurvePoint &point : curve) {
        const ImVec2 next = toScreen(point.temperature, point.boost);
        draw.AddLine(previous, next, accent, 2.0F);
        previous = next;
    }
    draw.AddLine(previous, {max.x, previous.y}, accent, 2.0F);
    for (std::size_t i = 0; i < curve.size(); ++i) {
        const bool active =
            static_cast<int>(i) == (dragged >= 0 ? dragged : hit);
        draw.AddCircleFilled(toScreen(curve[i].temperature, curve[i].boost),
                             active ? 8.0F : 6.0F,
                             active ? ImGui::GetColorU32(ImGuiCol_Text)
                                    : accent);
    }
    if (const int shown = dragged >= 0 ? dragged : hit;
        shown >= 0 && (dragged >= 0 || ImGui::IsItemHovered()))
        ImGui::SetTooltip("%d°C  %d%%", curve[shown].temperature,
                          curve[shown].boost);
    return changed;
}

std::string describeReply(const std::string &reply) {
    if (reply == "ok")
        return "Saved.";
    if (reply == "unsaved")
        return "Applied, but it could not be saved.";
    if (reply == "unsupported")
        return "No temperature or fan boost can be read here.";
    return "awccd did not accept it.";
}
} // namespace

void Gui::CurveTab(Daemon &daemon, Settings &saved, const Sensors &sensors,
                   int cpuBoost, int gpuBoost) {
    struct Editor {
        const char *title;
        const char *sensor;
        const char *verb;
        Curve Settings::*stored;
        Curve edited;
        bool modified{false};
        int dragged{-1};
    };
    static Editor editors[] = {
        {"CPU fans", "CPU", "curve cpu ", &Settings::cpuCurve, {}},
        {"GPU fans", "GPU", "curve gpu ", &Settings::gpuCurve, {}}};
    static std::string status;

    ImGui::Dummy(ImVec2(0, 5));
    bool enabled = saved.curveEnabled;
    if (ImGui::Checkbox("Use the fan curve", &enabled)) {
        const std::string reply =
            daemon.executeFromDaemon(enabled ? "curve on" : "curve off");
        if (reply == "ok" || reply == "unsaved")
            saved.curveEnabled = enabled;
        status = describeReply(reply);
    }

    bool modified = false;
    for (Editor &editor : editors) {
        if (!editor.modified && editor.dragged < 0)
            editor.edited = saved.*editor.stored;
        std::optional<int> temperature;
        for (const auto &temp : sensors.temps) {
            if (temp.name == editor.sensor)
                temperature = temp.value;
        }
        const int boost = editor.sensor[0] == 'C' ? cpuBoost : gpuBoost;
        ImGui::Dummy(ImVec2(0, 8));
        if (temperature)
            ImGui::Text("%s   %d\u00B0C, boost %d%%", editor.title,
                        *temperature, boost);
        else
            ImGui::TextUnformatted(editor.title);
        if (curvePlot(editor.title, editor.edited, temperature, editor.dragged))
            editor.modified = true;
        modified = modified || editor.modified;
    }

    ImGui::Dummy(ImVec2(0, 5));
    ImGui::TextUnformatted("Drag a point. Double-click adds one, right-click "
                           "removes it.");
    ImGui::Dummy(ImVec2(0, 5));
    ImGui::BeginDisabled(!modified);
    if (ImGui::Button("Apply curve", ImVec2(180, 0))) {
        for (Editor &editor : editors) {
            if (!editor.modified)
                continue;
            const std::string reply = daemon.executeFromDaemon(
                editor.verb + formatCurve(editor.edited));
            status = describeReply(reply);
            if (reply != "ok" && reply != "unsaved")
                break;
            saved.*editor.stored = editor.edited;
            editor.modified = false;
        }
    }
    ImGui::SameLine(0.0F, 10.0F);
    if (ImGui::Button("Undo changes", ImVec2(180, 0))) {
        for (Editor &editor : editors)
            editor.modified = false;
    }
    ImGui::EndDisabled();
    ImGui::TextUnformatted(status.c_str());
}
