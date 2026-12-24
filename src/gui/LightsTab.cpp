#include "Gui.h"
#include "helper.h"

#include <array>
#include <format>
#include <string>

namespace {
constexpr std::array PARTS{"Nothing",      "Lid logo", "Rear ring",
                           "Power button", "Keyboard", "Something else"};

int testing = -1; // the zone lit now, -1 outside a test
} // namespace

void Gui::EndZoneTest(EffectController &effects) {
    if (testing < 0)
        return;
    testing = -1;
    effects.EndZoneTest();
}

void Gui::LightsTab(Daemon &daemon, EffectController &effects,
                    const std::vector<std::uint8_t> &databaseZones,
                    Settings &saved) {
    static std::array<int, ZONE_LIMIT> answers{}; // index into PARTS
    static bool finished = false;
    static std::string status;

    ImGui::Dummy(ImVec2(0, 5));
    if (!effects.hasController()) {
        ImGui::TextUnformatted("No lighting controller found.");
        return;
    }
    const auto show = [&effects](int zone) {
        testing = zone;
        effects.ShowZone(static_cast<std::uint8_t>(zone));
    };
    const auto use = [&](const std::vector<std::uint8_t> &zones) {
        const std::string reply =
            daemon.executeFromDaemon("zones " + formatZones(zones));
        if (reply != "ok" && reply != "unsaved") {
            status = "awccd did not accept it.";
            return false;
        }
        saved.zones = zones;
        effects.setZones(zones.empty() ? databaseZones : zones);
        effects.DimZones(); // also restores zones dropped from the list
        status = reply == "ok" ? "Saved. Apply a colour to light them."
                               : "Applied, but it could not be saved.";
        return true;
    };

    if (testing >= 0) {
        ImGui::Text("Zone %d is lit white (%d of %d).", testing, testing + 1,
                    ZONE_LIMIT);
        ImGui::TextUnformatted("What lit up?");
        ImGui::Dummy(ImVec2(0, 5));
        for (std::size_t part = 0; part < PARTS.size(); ++part) {
            if (ImGui::Button(PARTS[part], ImVec2(280, 40))) {
                answers[testing] = static_cast<int>(part);
                if (testing + 1 < ZONE_LIMIT) {
                    show(testing + 1);
                } else {
                    EndZoneTest(effects);
                    finished = true;
                }
                return;
            }
            if (part % 2 == 0)
                ImGui::SameLine(0.0F, 10.0F);
        }
        ImGui::Dummy(ImVec2(0, 10));
        ImGui::BeginDisabled(testing == 0);
        if (ImGui::Button("Back", ImVec2(180, 0)))
            show(testing - 1);
        ImGui::EndDisabled();
        ImGui::SameLine(0.0F, 10.0F);
        if (ImGui::Button("Stop test", ImVec2(180, 0)))
            EndZoneTest(effects);
        return;
    }

    if (finished) {
        std::vector<std::uint8_t> zones;
        std::string report = std::format("{}, AW-ELC lighting zones:\n",
                                         Helper::getDeviceName());
        for (int zone = 0; zone < ZONE_LIMIT; ++zone) {
            if (answers[zone] == 0)
                continue;
            zones.push_back(static_cast<std::uint8_t>(zone));
            report += std::format("zone {}: {}\n", zone, PARTS[answers[zone]]);
        }
        if (zones.empty()) {
            ImGui::TextUnformatted("No zone lit anything up.");
        } else {
            ImGui::TextUnformatted(report.c_str());
        }
        ImGui::Dummy(ImVec2(0, 5));
        ImGui::BeginDisabled(zones.empty());
        if (ImGui::Button("Use these zones", ImVec2(180, 0)) && use(zones))
            finished = false;
        ImGui::SameLine(0.0F, 10.0F);
        if (ImGui::Button("Copy as text", ImVec2(180, 0))) {
            ImGui::SetClipboardText(report.c_str());
            status = "Copied.";
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0F, 10.0F);
        if (ImGui::Button("Close", ImVec2(120, 0))) {
            finished = false;
            status.clear();
        }
    } else {
        ImGui::TextWrapped(
            "Find which lighting zones this machine has, for the lid, the rear "
            "and the buttons. The test lights one zone at a time and saves "
            "nothing to the lighting controller.");
        ImGui::Dummy(ImVec2(0, 5));
        const std::string zones =
            formatZones(saved.zones.empty() ? databaseZones : saved.zones);
        ImGui::TextWrapped("AWCC now colours zones %s (%s).", zones.c_str(),
                           saved.zones.empty() ? "its device list"
                                               : "your zone test");
        ImGui::Dummy(ImVec2(0, 5));
        if (ImGui::Button("Start zone test", ImVec2(180, 0))) {
            answers.fill(0);
            status.clear();
            show(0);
        }
        if (!saved.zones.empty()) {
            ImGui::SameLine(0.0F, 10.0F);
            if (ImGui::Button("Use the device list", ImVec2(180, 0)))
                use({});
        }
    }
    ImGui::TextUnformatted(status.c_str());
}
