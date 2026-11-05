// Books the player reads. When the book menu opens, from a book lying in the world or from one in the
// inventory, the book's full text goes to the server (POST /api/v1/books/read), which keeps it, and a
// read_book player.action goes to the dialogue context, so NPCs know what the player read.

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

    private:
        // Game thread: reads the book the menu shows and where it was opened from, then sends the book
        // to the server and the read_book action to the context.
        static void reportOpenBook();

        // API worker: logs whether the server stored the read.
        static void onRecorded(const ApiResponse& argResponse);
    };
}
