// Host unit test: which Wayland toplevels Ocean accepts as Android apps.
#include "../../AndroidSurface.h"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
static void check(bool condition, const char *what)
{
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}

int main()
{
    const QByteArray android = OpenWaveAndroidPayloadLabel;
    check(openwaveAndroidApplicationId(android, "waydroid.com.android.deskclock")
          == "org.openwave.android.com.android.deskclock", "valid Android window maps to reserved ID");
    check(openwaveAndroidApplicationId(android + '\0', "waydroid.com.android.calculator2")
          == "org.openwave.android.com.android.calculator2", "NUL-terminated SO_PEERSEC label accepted");
    // Only the Android payload's kernel label is trusted, never the app_id alone.
    for (const char *label : {"system_u:system_r:openwave_app_t:s0", "system_u:system_r:openwave_shell_t:s0",
                              "system_u:system_r:openwave_android_t:s0:c1", "", "openwave_android_t"})
        check(openwaveAndroidApplicationId(label, "waydroid.com.android.deskclock").isEmpty(), label);
    // The full Android UI and malformed or spoofed app_ids are never accepted.
    for (const char *appId : {"Waydroid", "waydroid.", "waydroid.deskclock", "com.android.deskclock",
                              "waydroid.com.openwave..x", "waydroid.1com.a", "waydroid.com.a/b",
                              "waydroid.com.a b", "waydroid.com.android.deskclock\n", "WAYDROID.com.a.b",
                              "xwaydroid.com.a.b"})
        check(openwaveAndroidApplicationId(android, appId).isEmpty(), appId);
    const QString longPackage = "a." + QString(120, 'b');
    check(openwaveAndroidPackage("waydroid." + longPackage).isEmpty(), "IDs stay within 128 characters");
    check(openwaveAndroidApplicationIdPrefix("org.openwave.android.com.x"), "prefix recognised");
    check(!openwaveAndroidApplicationIdPrefix("com.openwave.settings"), "native ID is not Android");
    const QString a = "org.openwave.android.a.a", b = "org.openwave.android.b.b", c = "org.openwave.android.c.c";
    const QStringList installed{a, b, c};
    const QSet<QString> running{a, b};
    check(openwaveAndroidWindowOwner(a, false, b, true, running, installed) == b,
          "after A opens B inside Android the window belongs to B");
    check(openwaveAndroidWindowOwner(a, true, b, true, running, installed) == a,
          "an application the user just launched owns the window until Android shows it");
    check(openwaveAndroidWindowOwner(a, true, a, true, running, installed) == a, "pending launch already in front");
    check(openwaveAndroidWindowOwner(a, false, QString(), false, running, installed) == a,
          "unknown foreground falls back to the last launch");
    check(openwaveAndroidWindowOwner(a, false, c, true, running, installed) == a,
          "a foreground that is not running is ignored");
    check(openwaveAndroidWindowOwner(a, false, "org.openwave.android.x.x", true, running + QSet<QString>{"org.openwave.android.x.x"}, installed) == a,
          "a foreground appd does not list is ignored");
    check(openwaveAndroidWindowOwner("", false, "", true, running, installed).isEmpty(), "nothing in front, nothing launched");
    check(openwaveAndroidWindowOwner("org.openwave.android.gone.gone", true, b, true, running, installed) == b,
          "a pending launch that appd does not list never owns the window");
    check(openwaveAndroidRecencyOrder({b, a}, running, installed) == QStringList({b, a}), "recency order kept");
    check(openwaveAndroidRecencyOrder({c, b}, running, installed) == QStringList({b, a}),
          "not-running entries dropped, unmentioned running app appended");
    check(openwaveAndroidRecencyOrder({}, running, installed) == QStringList({a, b}), "no order: sorted");
    check(openwaveAndroidRecencyOrder({b, b, a}, running, installed) == QStringList({b, a}), "duplicates removed");
    if (!failures) std::puts("tst_androidsurface: all checks passed");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
