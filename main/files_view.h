#pragma once

// File manager on the device (Thêm › Quản lý tệp): the card's folders and
// files, folders first, a page at a time (swipe left/right). A tap opens a
// folder, a book (.epub/.txt) in the reader, a firmware (.bin) in the
// update screen; holding an entry opens its sheet: open, rename, delete
// (asked twice). The back button, BOOT or a swipe in from the left go up a
// folder, and out at the card's root. "Thư mục mới" at the bottom.

#include <string>
#include <vector>

#include "file_ops.h"
#include "gesture.h"
#include "ui.h"

class FilesView {
public:
    enum class Event {
        kNone,
        kExit,      // left the card's root
        kOpenBook,  // Path(): a book
        kInstall,   // Path(): a firmware image
        kRename,    // Path(): type its new name (the app's keyboard), then Rename()
        kNewFolder, // type the name, then MakeFolder()
    };

    /** Open at a card folder ("/" for the root). */
    void Open(const std::string& card_dir = "/");
    void Show();
    Event Touch(int x, int y, Gesture g);
    /** BOOT: up a folder; false at the root (leave). */
    bool Up();
    const std::string& Path() const { return target_; }
    /** The current folder as a full path. */
    std::string Dir() const;

    /** The open book, which cannot be deleted or renamed here. */
    void SetProtected(const std::string& abs) { protected_ = abs; }
    /** Results of kRename / kNewFolder (a message shown at the top). */
    void Rename(const std::string& new_name);
    void MakeFolder(const std::string& name);

private:
    void ShowSheet(int index);
    bool IsProtected(const std::string& abs) const;

    std::string dir_ = "/"; // card path
    std::vector<fileops::Entry> entries_;
    int page_ = 0, pages_ = 1;
    std::string message_;
    std::string target_;
    std::string protected_; // the open book (full path)
    std::vector<std::pair<ui::Rect, int>> rows_;
    ui::Rect new_folder_;
    // The sheet of a held entry.
    bool sheet_open_ = false;
    int sheet_index_ = -1;
    bool delete_armed_ = false;
    std::vector<int> sheet_actions_; // 0 open, 1 rename, 2 delete
    ui::Sheet sheet_;
};
