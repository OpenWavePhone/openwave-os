// Starts an x86_64 image in QEMU for a test. The image itself isn't changed, unless that is asked for.
#include "base.h"
#include "digest.h"
#include "json.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <regex>
#include <set>
#include <thread>

#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using Clock = std::chrono::steady_clock;
constexpr int width = 544, height = 960;

void pause(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

// The running QEMU and its control socket
class Machine {
public:
    explicit Machine(const std::string &name) : socket_file("/tmp/openwave-" + name + "-" + std::to_string(::getpid()) + ".qmp") {}
    ~Machine()
    {
        if (running())
            stop();
        ::unlink(socket_file.c_str());
    }

    Words control_options() const { return {"-qmp", "unix:" + socket_file + ",server=on,wait=off"}; }
    void start(const Command &command) { child = begin_program(command); }

    bool running()
    {
        int state;
        if (child <= 0)
            return false;
        if (::waitpid(child, &state, WNOHANG) != child)
            return true;
        finish(state);
        return false;
    }
    bool finished_within(int seconds)
    {
        for (const auto end = Clock::now() + std::chrono::seconds(seconds); running(); pause(100))
            if (Clock::now() > end)
                return false;
        return true;
    }
    void stop()
    {
        ::kill(child, SIGTERM);
        if (!finished_within(10)) {
            ::kill(child, SIGKILL);
            finished_within(10);
        }
    }

    void tell(const std::string &command, const Json &arguments = {}) const
    {
        const int line = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        struct Closer {
            int line;
            ~Closer() { ::close(line); }
        } const closer{line};
        struct sockaddr_un address = {};
        address.sun_family = AF_UNIX;
        socket_file.copy(address.sun_path, sizeof address.sun_path - 1);
        const struct timeval patience = {10, 0};
        ::setsockopt(line, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
        if (line < 0 || ::connect(line, reinterpret_cast<const struct sockaddr *>(&address), sizeof address) < 0)
            fail(std::string("Cannot reach QEMU: ") + std::strerror(errno));
        std::string waiting;
        next(line, waiting); // its greeting
        ask(line, waiting, Json::object({{"execute", "qmp_capabilities"}}));
        Json request = Json::object({{"execute", command}});
        if (arguments.kind != Json::Kind::nothing)
            request["arguments"] = arguments;
        ask(line, waiting, request);
    }
    void take_picture(const Path &file) const { tell("screendump", Json::object({{"filename", file.string()}, {"format", "png"}})); }

    int code = 0;

private:
    static Json next(int line, std::string &waiting)
    {
        for (;;) {
            if (const size_t end = waiting.find('\n'); end != waiting.npos) {
                const Json reply = Json::parse(waiting.substr(0, end));
                waiting.erase(0, end + 1);
                return reply;
            }
            char part[4096];
            const ssize_t size = ::recv(line, part, sizeof part, 0);
            if (size <= 0)
                fail("QEMU didn't answer");
            waiting.append(part, size_t(size));
        }
    }
    static void ask(int line, std::string &waiting, const Json &request)
    {
        const std::string text = request.dump(0) + "\n";
        if (::send(line, text.data(), text.size(), MSG_NOSIGNAL) != ssize_t(text.size()))
            fail("QEMU didn't listen");
        for (;;) {
            const Json reply = next(line, waiting);
            if (reply.find("error"))
                fail(reply.dump(0));
            if (reply.find("return"))
                return;
        }
    }
    void finish(int state)
    {
        code = WIFEXITED(state) ? WEXITSTATUS(state) : -WTERMSIG(state);
        child = 0;
    }

    const std::string socket_file;
    pid_t child = 0;
};

Words acceleration()
{
    if (::access("/dev/kvm", R_OK | W_OK) == 0)
        return {"-accel", "kvm", "-cpu", "host"};
    return {"-accel", "tcg,thread=multi", "-cpu", "max"};
}

void add(Words &words, const Words &more)
{
    words.insert(words.end(), more.begin(), more.end());
}

Path new_folder(const std::string &name)
{
    const Path folder = fs::absolute(name);
    if (present(folder))
        fail(folder.string() + " exists already");
    make_folders(folder);
    return folder;
}

int number(Options &options, const std::string &name, int otherwise)
{
    const std::string text = options.value(name, std::to_string(otherwise));
    if (!is_number(text) || text.size() > 6)
        options.refuse(name + " must be a number");
    return std::stoi(text);
}

} // namespace

int boot_test_command(const Words &given)
{
    Options options(given, "Usage: openwave-tool test-boot --image FILE --output NEW-FOLDER [OPTIONS]\n"
                           "  --data-image FILE       the user's disk; without it, the start with a missing disk is tested\n"
                           "  --kernel FILE           default: out/linux/arch/x86/boot/bzImage\n"
                           "  --selinux MODE          enforcing (default), permissive, off, or config for what the image says\n"
                           "  --seconds NUMBER        how long it may run; default: 90\n"
                           "  --memory MB             default: 2048\n"
                           "  --smp NUMBER            processors; default: 2\n"
                           "  --nic ARGUMENT          QEMU's network, for example user,model=virtio-net-pci; default: none\n"
                           "  --run COMMAND           runs in the system, which turns itself off afterwards\n"
                           "  --target UNIT           what systemd starts instead of its default\n"
                           "  --extra WORDS           more words for the kernel's command line\n"
                           "  --audit-unlimited       show every SELinux denial, also if there are many at once\n"
                           "  --graphics              with a display, but without a window\n"
                           "  --screenshot SECONDS    a picture after that time; can be repeated, needs --graphics\n"
                           "  --window                show the display in a window\n"
                           "  --keep-changes          write into the images, which have to be in out/");
    const bool window = options.flag("--window"), graphics = options.flag("--graphics") || window;
    const bool every_denial = options.flag("--audit-unlimited"), keep = options.flag("--keep-changes");
    const int seconds = number(options, "--seconds", 90), memory = number(options, "--memory", 2048), processors = number(options, "--smp", 2);
    const std::string selinux = options.value("--selinux", "enforcing"), program = options.value("--run"), unit = options.value("--target");
    const std::string extra = options.value("--extra"), network = options.value("--nic", "none");
    std::vector<int> pictures;
    for (const std::string &when : options.values("--screenshot")) {
        if (!is_number(when) || when.size() > 6)
            options.refuse("--screenshot must be a number");
        pictures.push_back(std::stoi(when));
    }
    std::sort(pictures.begin(), pictures.end());
    const Path image = real(options.needed("--image")), kernel = real(options.value("--kernel", root() / "out/linux/arch/x86/boot/bzImage"));
    const std::string data_name = options.value("--data-image"), output_name = options.needed("--output");
    const Path data = data_name.empty() ? Path() : real(data_name);
    options.rest(0, 0);
    if (!one_of(selinux, {"enforcing", "permissive", "off", "config"}))
        options.refuse("--selinux must be enforcing, permissive, off or config");
    if (!pictures.empty() && !graphics)
        options.refuse("--screenshot needs --graphics");
    if (has(program, "\""))
        options.refuse("--run must not contain double quotes");
    if (!is_file(image) || !is_file(kernel))
        options.refuse("image and kernel must exist");
    if (!data.empty() && !is_file(data))
        options.refuse("the userdata image must exist");
    for (const Path &each : {image, data})
        if (keep && !each.empty() && !below(each, real(root() / "out")) && !below(each, root() / "out"))
            options.refuse("--keep-changes only works on images under out/");
    const Path output = new_folder(output_name), serial = output / "serial.log";

    Words kernel_words = {"root=/dev/vda", "rw", "rootfstype=ext4"};
    if (!every_denial)
        kernel_words.push_back("init=/sbin/init");
    add(kernel_words, {"console=ttyS0,115200", "loglevel=7", "ignore_loglevel", "systemd.log_target=console", "systemd.log_level=info",
                       "systemd.journald.forward_to_console=1", "audit=1", "audit_backlog_limit=32768"});
    if (every_denial)
        kernel_words.push_back("init=/bin/sh");
    if (selinux == "off")
        kernel_words.push_back("selinux=0");
    else
        add(kernel_words, {"security=selinux", "selinux=1"});
    if (selinux == "enforcing" || selinux == "permissive")
        kernel_words.push_back(selinux == "enforcing" ? "enforcing=1" : "enforcing=0");
    if (!unit.empty())
        kernel_words.push_back("systemd.unit=" + unit);
    if (!program.empty())
        add(kernel_words, {"systemd.run=\"" + program + "\"", "systemd.run_success_action=poweroff-force", "systemd.run_failure_action=poweroff-force"});
    if (graphics)
        add(kernel_words, {"video=Virtual-1:544x960@60e", "OPENWAVE_DISPLAY_MODE=544x960", "OPENWAVE_QEMU_POINTER=1"});
    if (!extra.empty())
        kernel_words.push_back(extra);
    if (every_denial)
        add(kernel_words, {"--", "-c", "\"mount -t proc proc /proc; echo 0 > /proc/sys/kernel/printk_ratelimit; exec /sbin/init\""});

    Machine machine("systemd-boot");
    Words words = {"qemu-system-x86_64", "-name", "OpenWave systemd test", "-machine", "q35"};
    add(words, acceleration());
    add(words, {"-smp", std::to_string(processors), "-m", std::to_string(memory), "-kernel", kernel, "-append", join(kernel_words, " "),
                "-drive", "if=none,id=root,file=" + image.string() + ",format=raw", "-device", "virtio-blk-pci,drive=root"});
    if (!data.empty())
        add(words, {"-drive", "if=none,id=data,file=" + data.string() + ",format=raw", "-device", "virtio-blk-pci,drive=data"});
    if (!keep)
        words.push_back("-snapshot");
    add(words, {"-nic", network, "-display", window ? "gtk,gl=on,zoom-to-fit=off" : "none", "-monitor", "none", "-serial", "file:" + serial.string(),
                "-no-reboot"});
    if (graphics) {
        add(words, {"-device", std::string(window ? "virtio-vga-gl" : "virtio-vga") + ",xres=544,yres=960", "-device", "virtio-keyboard-pci",
                    "-device", "qemu-xhci,id=usb", "-device", "usb-tablet,bus=usb.0"});
        add(words, machine.control_options());
    }
    Words shown;
    for (const std::string &word : words)
        shown.push_back(quoted(word));
    write(output / "command.txt", join(shown, " ") + "\n");
    write(output / "hashes.txt", "image " + sha256_of_file(image) + "\nkernel " + sha256_of_file(kernel) + "\n"
              + (data.empty() ? "" : "data " + sha256_of_file(data) + "\n"));

    const auto started = Clock::now();
    const auto passed = [&] { return std::chrono::duration<double>(Clock::now() - started).count(); };
    bool too_long = false;
    machine.start({.words = words, .output = output / "qemu-output.txt", .both = true});
    for (; machine.running(); pause(500)) {
        if (!pictures.empty() && passed() >= pictures.front()) {
            char name[40];
            std::snprintf(name, sizeof name, "screenshot-%04ds", pictures.front());
            pictures.erase(pictures.begin());
            try {
                machine.take_picture(output / (std::string(name) + ".png"));
            } catch (const std::exception &problem) {
                write(output / (std::string(name) + ".error"), std::string(problem.what()) + "\n");
            }
        }
        if (passed() >= seconds) {
            too_long = true;
            machine.stop();
            break;
        }
    }
    say("qemu exited with " + std::to_string(machine.code) + (too_long ? " (timed out)" : "") + "; log: " + serial.string());
    return 0;
}

// The app test. Its script runs in the system (userspace/.qa/appdeploy.start) and asks for taps, keys and pictures over the serial line.

namespace {

class Fingers {
public:
    explicit Fingers(const Machine &machine) : machine(machine) {}

    void tap(double x, double y)
    {
        point(x, y);
        press(true);
        pause(80);
        press(false);
    }
    void hold(double x, double y)
    {
        point(x, y);
        press(true);
        pause(1300);
        press(false);
    }
    void swipe(double x, double y, double to_x, double to_y)
    {
        constexpr int steps = 14;
        point(x, y);
        press(true);
        for (int step = 1; step <= steps; ++step) {
            point(x + (to_x - x) * step / steps, y + (to_y - y) * step / steps);
            pause(40);
        }
        press(false);
    }
    void keys(const std::string &names)
    {
        Json all = Json::list();
        for (const std::string &name : split(names, '+'))
            all.items.push_back(Json::object({{"type", "qcode"}, {"data", name}}));
        machine.tell("send-key", Json::object({{"keys", all}, {"hold-time", 80}}));
    }

private:
    void send(const std::vector<Json> &events)
    {
        Json all = Json::list();
        all.items = events;
        machine.tell("input-send-event", Json::object({{"events", all}}));
    }
    void point(double x, double y)
    {
        const auto place = [](const char *axis, double at, int size) {
            return Json::object({{"type", "abs"}, {"data", Json::object({{"axis", axis}, {"value", std::min(32767, int(at * 32767 / (size - 1)))}})}});
        };
        send({place("x", x, width), place("y", y, height)});
    }
    void press(bool down)
    {
        send({Json::object({{"type", "btn"}, {"data", Json::object({{"down", down}, {"button", "left"}})}})});
    }

    const Machine &machine;
};

} // namespace

int apps_test_command(const Words &given)
{
    Options options(given, "Usage: openwave-tool test-appdeploy --image FILE --data-image FILE --output NEW-FOLDER [OPTIONS]\n"
                           "  --kernel FILE     default: out/linux/arch/x86/boot/bzImage\n"
                           "  --seconds NUMBER  how long it may run; default: 900\n"
                           "  --gtk             show the display in a window\n"
                           "  --only PART       menu, browser, webapp, prompt, userpkg, pinning or fileopen\n"
                           "  --cancel X,Y      where the Cancel button is; default: 315,565\n"
                           "  --accept X,Y      where the Install, Update or Remove button is; default: 425,565");
    const bool window = options.flag("--gtk");
    const int seconds = number(options, "--seconds", 900);
    const std::string cancel = options.value("--cancel", "315,565"), accept = options.value("--accept", "425,565"), only = options.value("--only");
    const Path image = existing(options.needed("--image")), data = existing(options.needed("--data-image"));
    const Path kernel = existing(options.value("--kernel", root() / "out/linux/arch/x86/boot/bzImage"));
    const std::string output_name = options.needed("--output");
    options.rest(0, 0);
    if (!only.empty() && !one_of(only, {"menu", "browser", "webapp", "prompt", "userpkg", "pinning", "fileopen"}))
        options.refuse("There is no part " + only);
    const Path output = new_folder(output_name), serial = output / "serial.log";

    Machine machine("appdeploy");
    const std::string size = ",xres=" + std::to_string(width) + ",yres=" + std::to_string(height);
    Words words = {"qemu-system-x86_64", "-name", "OpenWave appdeploy validation", "-machine", "q35"};
    add(words, acceleration());
    add(words, {"-smp", "4", "-m", "3072", "-kernel", kernel, "-append",
                "root=/dev/vda rw rootfstype=ext4 console=ttyS0,115200 loglevel=7 ignore_loglevel "
                "systemd.log_target=console systemd.journald.forward_to_console=1 "
                "audit=1 audit_backlog_limit=32768 security=selinux selinux=1 enforcing=1 openwave.qa=appdeploy "
                "OPENWAVE_QEMU_POINTER=1 video=Virtual-1:544x960@60e OPENWAVE_DISPLAY_MODE=544x960 "
                "adqa.cancel=" + cancel + " adqa.accept=" + accept + (only.empty() ? "" : " adqa.only=" + only)
                    + " init=/bin/sh -- -c \"mount -t proc proc /proc; echo 0 > /proc/sys/kernel/printk_ratelimit; exec /sbin/init\"",
                "-drive", "if=none,id=openwave-root,file=" + image.string() + ",format=raw", "-device", "virtio-blk-pci,drive=openwave-root",
                "-drive", "if=none,id=openwave-data,file=" + data.string() + ",format=raw", "-device", "virtio-blk-pci,drive=openwave-data",
                "-snapshot", "-nic", "none", "-no-reboot", "-audiodev", "none,id=openwave-audio", "-device",
                "virtio-sound-pci,audiodev=openwave-audio"});
    if (window)
        add(words, {"-device", "virtio-vga-gl" + size, "-display", "gtk,gl=on,zoom-to-fit=off"});
    else
        add(words, {"-device", "virtio-vga" + size, "-display", "none"});
    add(words, {"-device", "virtio-keyboard-pci", "-device", "qemu-xhci,id=openwave-usb", "-device", "usb-tablet,bus=openwave-usb.0", "-serial",
                "file:" + serial.string(), "-monitor", "none"});
    add(words, machine.control_options());
    write(output / "command.json", Json(words).dump() + "\n");

    static const std::regex request("ADQA UI (shot|tap|key|hold|swipe) ([^\r\n]*?) ?seq=([0-9]+)");
    Fingers fingers(machine);
    std::set<std::string> done;
    Json log = Json::list();
    std::string state = "timeout";
    const auto end = Clock::now() + std::chrono::seconds(seconds);
    machine.start({.words = words, .output = output / "host.log", .both = true});
    for (; machine.running() && Clock::now() < end; pause(250)) {
        const std::string text = is_file(serial) ? read(serial) : "";
        for (std::sregex_iterator each(text.begin(), text.end(), request), last; each != last; ++each) {
            const std::string kind = (*each)[1], sequence = (*each)[3];
            const Words values = fields((*each)[2].str());
            const size_t needed = kind == "tap" || kind == "hold" ? 2 : kind == "swipe" ? 4 : 1;
            if (values.size() != needed || !done.insert(sequence).second)
                continue;
            Json entry = Json::object({{"seq", std::stol(sequence)}, {"kind", kind}, {"what", values}});
            try {
                const auto at = [&](size_t i) { return std::stod(values[i]); };
                if (kind == "shot")
                    machine.take_picture(output / (Path(values[0]).filename().string() + ".png"));
                else if (kind == "tap")
                    fingers.tap(at(0), at(1));
                else if (kind == "hold")
                    fingers.hold(at(0), at(1));
                else if (kind == "swipe")
                    fingers.swipe(at(0), at(1), at(2), at(3));
                else
                    fingers.keys(values[0]);
                entry["done"] = true;
            } catch (const std::exception &problem) {
                entry["done"] = false;
                entry["error"] = problem.what();
            }
            log.items.push_back(entry);
            write(output / "ui.json", log.dump() + "\n");
        }
        if (has(text, "ADQA_DONE")) {
            state = "finished";
            break;
        }
    }
    if (state == "finished") {
        try {
            machine.take_picture(output / "final.png");
            machine.tell("system_powerdown");
            machine.finished_within(60);
        } catch (const std::exception &) {
            // It is stopped below.
        }
    }
    if (machine.running())
        machine.stop();

    size_t passes = 0;
    Words failures, denials, modes;
    for (const std::string &line : lines(is_file(serial) ? read(serial) : "")) {
        passes += starts(line, "ADQA PASS ");
        if (starts(line, "ADQA FAIL "))
            failures.push_back(line.substr(10));
        if (has(line, "avc:") && has(line, "denied"))
            denials.push_back(line);
        if (const auto mode = cut(line, "ADQA_BEGIN selinux=").second; !fields(mode).empty())
            modes.push_back(fields(mode)[0]);
    }
    write(output / "avc.txt", join(denials, "\n") + (denials.empty() ? "" : "\n"));
    const Json report = Json::object({{"status", state}, {"pass", passes}, {"fail", failures.size()}, {"failures", failures},
                                      {"avc_denials", denials.size()}, {"selinux", modes}});
    write(output / "report.json", report.dump() + "\n");
    say(report.dump());
    return state == "finished" && failures.empty() ? 0 : 1;
}
