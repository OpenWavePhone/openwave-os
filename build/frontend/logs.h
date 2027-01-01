// The logs of a build in out/. The previous ones are kept with .old at the end.
#pragma once

#include "json.h"
#include "progress.h"

#include <cstdio>

class Logs : public Watcher {
public:
    explicit Logs(const Path &folder);
    ~Logs() override;
    void line(const std::string &text);                                        // build.log
    void detail(const std::string &text);                                      // verbose.log.gz
    void problem(const std::string &text);                                     // error.log
    void message(std::string_view from_ninja);                                 // build_progress.pb
    void started(Action &action, const Counts &counts) override;
    void finished(const Result &result, const Counts &counts) override;
    void said(Level level, const std::string &text) override;
    void close(Json metrics);

private:
    Path replaced(const std::string &name) const;

    const Path folder;
    FILE *build, *errors, *verbose, *messages;
    Json trace = Json::list();
    std::vector<std::pair<double, Json>> times;
    Words failures;
};

Json seconds(double value);
// Without passwords and tokens
std::string redacted(const std::string &text);
