// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

// The guard that keeps a test run from replacing the developer's settings.
//
// Config::save() writes the whole singleton, and no test loads it first, so any
// save from a test process would overwrite ~/Library/MAGDA/config.json with
// defaults. TestConfigRedirect.cpp points MAGDA_CONFIG_FILE somewhere
// disposable before main(); this asserts it actually took, so the protection
// cannot rot silently.

#include <catch2/catch_test_macros.hpp>

#include "magda/daw/core/AppPaths.hpp"
#include "magda/daw/core/Config.hpp"

TEST_CASE("Tests never address the real settings file", "[config][config-path]") {
    const auto configFile = magda::paths::configFile();
    const auto real = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                          .getChildFile("MAGDA")
                          .getChildFile("config.json");

    REQUIRE(configFile != real);
    REQUIRE_FALSE(configFile.getFullPathName().isEmpty());
}

TEST_CASE("A settings file that cannot be read is kept before defaults replace it",
          "[config][m3-core-12]") {
    auto& config = magda::Config::getInstance();
    const auto file = magda::paths::configFile();
    config.save();
    const auto original = file.loadFileAsString();
    const auto keptFiles = [&file] {
        return file.getParentDirectory().findChildFiles(juce::File::findFiles, false,
                                                        file.getFileName() + ".corrupt-*");
    };
    for (const auto& stale : keptFiles())
        stale.deleteFile();

    const juce::String damaged = "{ \"theme\": \"dark\", \"customPluginPaths\": [";
    REQUIRE(file.replaceWithText(damaged));
    config.load();
    config.save();

    const auto kept = keptFiles();
    REQUIRE(kept.size() == 1);
    CHECK(kept[0].loadFileAsString() == damaged);

    kept[0].deleteFile();
    REQUIRE(file.replaceWithText(original));
    config.load();
}

TEST_CASE("A save leaves the settings another process wrote since this one read the file",
          "[config]") {
    auto& config = magda::Config::getInstance();
    const auto file = magda::paths::configFile();
    config.save();
    const auto original = file.loadFileAsString();
    config.load();
    const auto countBefore = config.getTotalPluginCount();
    const auto clientsBefore = config.getRemoteApiClients();

    // The other process: a theme at the top level, a port inside an object this one also edits.
    juce::var other;
    REQUIRE(juce::JSON::parse(original, other).wasOk());
    other.getDynamicObject()->setProperty("theme", "chosen-in-the-other-process");
    other["remoteApi"].getDynamicObject()->setProperty("port", 45678);
    REQUIRE(file.replaceWithText(juce::JSON::toString(other)));

    auto* client = new juce::DynamicObject();
    client->setProperty("name", "worker");
    config.setTotalPluginCount(countBefore + 7);
    config.setRemoteApiClients(juce::Array<juce::var>{juce::var(client)});
    config.save();

    juce::var written;
    REQUIRE(juce::JSON::parse(file.loadFileAsString(), written).wasOk());
    CHECK(written["theme"].toString() == "chosen-in-the-other-process");
    CHECK(static_cast<int>(written["remoteApi"]["port"]) == 45678);
    CHECK(static_cast<int>(written["totalPluginCount"]) == countBefore + 7);
    REQUIRE(written["remoteApi"]["clients"].isArray());
    CHECK(written["remoteApi"]["clients"].getArray()->size() == 1);

    config.setTotalPluginCount(countBefore);
    config.setRemoteApiClients(clientsBefore);
    REQUIRE(file.replaceWithText(original));
    config.load();
}
