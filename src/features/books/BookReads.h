// Books the player reads. When the book menu opens, from a book lying in the world or from one in the
// inventory, the book's full text goes to the server (POST /api/v1/books/read). The server keeps the
// text and records the read as a read_book player.action context event, so NPCs know what the player
// read; the plugin sends no context event of its own for it. The chat key pressed while a book is open
// asks the NPC who would answer a typed line to summarize that book.

#pragma once

#include "net/ApiClient.h"

#include <cstddef>

namespace chim {
    // Reads the open book and reports it. Every public method runs on the game's main thread.
    class BookReads {
    public:
        static constexpr auto READ_PATH = "/api/v1/books/read";
        // Longest book text sent, the server's limit; vanilla books are far shorter.
        static constexpr std::size_t MAX_CONTENT_LENGTH = 200000;

        // The book menu opened. The book is read in a game task, once the menu has its target.
        static void onBookMenuOpened();

        // The chat key was pressed. While the book menu shows a book, asks the NPC who would answer a
        // typed line to summarize it and returns true; returns false, doing nothing, when no book is open.
        static bool onChatKey();

    private:
        // Game thread: reads the book the menu shows and where it was opened from, and sends it to the
        // server with the followers nearby.
        static void reportOpenBook();

        // API worker: logs whether the server stored the read.
        static void onRecorded(const ApiResponse& argResponse);
    };
}
