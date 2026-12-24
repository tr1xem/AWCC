class Helper {
  public:
    static const char *getDeviceName();
    // Sets the active profile of power-profiles-daemon, which KDE and GNOME
    // show. False if it was not asked because the service is not running.
    static bool setPowerProfile(const char *profile);
};
