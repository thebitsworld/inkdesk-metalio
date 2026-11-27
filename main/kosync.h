#pragma once

// KOReader sync (KOSync): reading positions shared with KOReader and other
// readers through a sync server (CrossPoint's https://sync.crosspointreader.com
// by default, KOReader's https://sync.koreader.rocks, or one's own). The protocol: JSON over HTTP(S), the user name and the MD5 of
// the password in x-auth-user / x-auth-key headers;
//   POST /users/create, GET /users/auth,
//   GET /syncs/progress/<document id>, PUT /syncs/progress.
// The server, the user and the password's MD5 are kept in NVS "kosync".
// Positions: kosync_map.h.

#include <cstdint>
#include <string>

class KoSync {
public:
    static KoSync& Get();

    // CrossPoint's free server (as CrossPoint and xteink-pokemon-game); it
    // speaks the KOSync protocol, so KOReader can use it too.
    static constexpr const char* kDefaultServer = "https://sync.crosspointreader.com";

    void Load();
    bool Configured() const { return !user_.empty() && !key_.empty(); }
    const std::string& Server() const { return server_; }
    const std::string& User() const { return user_; }
    bool HasPassword() const { return !key_.empty(); }
    void SetServer(const std::string& url);
    void SetUser(const std::string& user);
    void SetPassword(const std::string& password); // kept as its MD5 only

    // Options (as CrossPoint's KOReader sync settings):
    /** Book ids from the file name instead of its content (KOReader "filename" matching). */
    bool MatchByName() const { return by_name_; }
    /** Another place on the server: take the one further in the book (CrossPoint "smart sync") instead of asking. */
    bool Smart() const { return smart_; }
    /** Sync when a book opens, and send the place when leaving it or going to standby. */
    bool Auto() const { return auto_; }
    void ToggleMatchByName();
    void ToggleSmart();
    void ToggleAuto();
    /** The document id of a book file by the chosen matching. */
    std::string DocumentId(const std::string& path) const;

    enum class Result { Ok, NoAccount, AuthFailed, UserExists, NotFound, Network, Server };
    static const char* Describe(Result r);

    Result Login();
    Result Register();

    struct Remote {
        std::string progress; // XPointer (KOReader) or what the other reader sent
        double percentage = 0; // 0..1
        std::string device;
        std::string device_id;
        int64_t timestamp = 0;
    };
    Result Pull(const std::string& document, Remote* out);
    Result Push(const std::string& document, const std::string& progress, double percentage);

    /** This reader's id on the server (MD5 of its MAC address). */
    std::string DeviceId() const;

private:
    void Save() const;

    std::string server_ = kDefaultServer;
    std::string user_;
    std::string key_; // MD5 of the password
    bool by_name_ = false, smart_ = false, auto_ = false;
};
