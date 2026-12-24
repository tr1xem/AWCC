{ lib, pkgs, config, ... }:

let
  cfg = config.services.awcc;
  defaultPackage = (pkgs.callPackage ./package.nix { waylandScanner = pkgs."wayland-scanner"; }).overrideAttrs (old: {
    preConfigure = (old.preConfigure or "") + ''

      # NixOS patches

      # Font footer null dereference (--gui SIGSEGV)
      sed -i '/^         ImFont \&fontbold, int \&brightness, EffectController \&effects,$/a\         ImFont \&fontfooter,' include/Gui.h
      sed -i 's/EffectController \&effects, bool \&turbo)/EffectController \&effects, ImFont \&fontfooter, bool \&turbo)/' src/gui/Gui.cpp
      sed -i '/^        static ImGuiIO \&io = ImGui::GetIO();$/,/^        ImGui::PushFont(fontfooter);$/c\        ImGui::PushFont(\&fontfooter);' src/gui/Gui.cpp
      sed -i '/roboto_light, static_cast<int>(roboto_light_len), 17\.0F, \&cfg);/a\
        ImFont *fontfooter = io.Fonts->AddFontFromMemoryTTF(\
            roboto_medium, roboto_medium_len, 15.0F, \&cfg);' src/gui/Render.cpp
      sed -i 's/\*smallFont, \*fontbold, brightness, effects, turbo)/*smallFont, *fontbold, brightness, effects, *fontfooter, turbo)/' src/gui/Render.cpp

      # Allow root (sudo) clients to connect to daemon
      # sed -i 's|cred.uid != EXPECTED_UID|cred.uid != EXPECTED_UID \&\& cred.uid != 0|' src/Daemon.cpp
    '';
  });
in {
  options.services.awcc = {
    enable = lib.mkEnableOption "AWCC daemon and udev rules";

    package = lib.mkOption {
      type = lib.types.package;
      default = defaultPackage;
      defaultText = lib.literalExpression "(pkgs.callPackage ./package.nix { }).overrideAttrs ...";
      description = "AWCC package to use (patched for NixOS compat)";
    };

    daemon = {
      enable = lib.mkOption {
        type = lib.types.bool;
        default = true;
        description = "Enable the AWCC systemd daemon";
      };
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ cfg.package ];

    services.udev.packages = [ cfg.package ];

    environment.etc."awcc/database.json".source = "${cfg.package}/share/awcc/database.json";

    systemd.services.awccd = lib.mkIf cfg.daemon.enable {
      description = "Alienware Command Centre Daemon";
      documentation = [ "https://github.com/tr1xem/AWCC" ];
      after = [ "multi-user.target" ];
      wants = [ "multi-user.target" ];
      wantedBy = [ "multi-user.target" ];
      path = with pkgs; [ bash coreutils-full ];
      serviceConfig = {
        Type = "simple";
        ExecStartPre = "-${pkgs.coreutils}/bin/rm -f /tmp/awcc.sock";
        ExecStart = "${cfg.package}/bin/awcc -d -v";
        ExecStop = "${pkgs.coreutils}/bin/kill -TERM $MAINPID";
        Restart = "always";
        RestartSec = "5";
        User = "root";
        Group = "root";
      };
    };
  };
}
