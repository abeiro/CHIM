// Books the player reads. When the book menu opens, from a book lying in the world or from one in the
// inventory, the book's full text goes to the server (POST /api/v1/books/read). The server keeps the
// text and records the read as a read_book player.action context event, so NPCs know what the player
// read; the plugin sends no context event of its own for it. The chat key pressed while a book is open
// asks the NPC who would answer a typed line to summarize that book. Shift with the chat key instead asks
// the selected private narrator to read the open book aloud, once the server has recorded it in this load.

#pragma once

#include "net/ApiClient.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace chim {
    // Reads the open book and reports it. Every public method runs on the game's main thread.
    class BookReads {
    public:
        static constexpr auto READ_PATH = "/api/v1/books/read";
        // Longest book text sent, the server's limit; vanilla books are far shorter.
        static constexpr std::size_t MAX_CONTENT_LENGTH = 200000;

        // The book menu opened. At once makes the previous read unusable by the narrator; the book is then
        // read in a game task, once the menu has its target.
        static void onBookMenuOpened();

        // The chat key was pressed. While the book menu shows a book, asks the NPC who would answer a
        // typed line to summarize it and returns true; returns false, doing nothing, when no book is open.
        static bool onChatKey();

        // Shift and the chat key were pressed. While the book menu shows a book the server recorded in this
        // load, arms the selected narrator's reading of it (see NarratorDialogue::requestBook) and returns
        // true, even when nothing could be armed, so the chat never opens over a book; false when no book is open.
        static bool onNarratorReadKey();

    private:
        // Game thread: reads the book the menu shows and where it was opened from, and sends it to the
        // server with the followers nearby. Only while argCapture is still the newest menu opening does
        // the read become the one the narrator may use once recorded.
        static void reportOpenBook(std::uint64_t argCapture);

        // API worker: logs whether the server stored the read of argRid in the load argEpoch, and marks
        // that book recorded only on success and only while argCapture is still the newest capture.
        static void onRecorded(const ApiResponse& argResponse, std::uint64_t argEpoch, std::uint64_t argCapture, const std::string& argRid);
    };
}
