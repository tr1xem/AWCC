{ lib, pkgs, config, ... }:

let
  cfg = config.services.awcc;
  defaultPackage = (pkgs.callPackage ./package.nix { waylandScanner = pkgs."wayland-scanner"; }).overrideAttrs (old: {
    preConfigure = (old.preConfigure or "") + ''

      # NixOS patches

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
