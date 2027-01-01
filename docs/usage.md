# Usage

## Moving around

The firmware reopens the book, map, article, or audio screen that was last active. A tap opens the current screen's menu; the icon strip at its top leads to tools, files, maps, the [local internet](#local-internet), audio, and the library.

Touch input is acknowledged before slower e-ink refreshes finish. The control under the finger turns grey at once. A map drag draws a dotted circle where it started. Full refreshes still take longer than the initial feedback. [UI feedback](ui-feedback.md) has the details.

Screen shades under Tools > Display chooses how the screen is drawn. Three shades, black, light gray and white, are faster; edges are rougher and pictures are made of dots. With 16 they are smoother and slower.

Physical buttons can be reassigned under Tools > Controls > Button mapping. The two keys right of Home are Left and Right there, each with its own tap, double tap, and long press.

## Books

The library lists all books with how much of each is read. Tap a book in the list to see its cover, and the cover to open the book; hold either for details and library actions. Beside the cover, All, Reading, Unread, and Finished choose which books are in the list, and Title, Author, and Date its order: authors by surname, dates with the newest files on the card first. The plus opens the file transfer. While reading, use the screen edges, swipe, or page keys to turn pages. Tap the middle of the page for the reader menu. Its glasses open the settings for reading, font, and layout. Tap the title or progress at its foot to go to a chapter, bookmark, clipping, or percentage; hold a bookmark to rename or delete it, or a clipping to delete it.

A book with an [X-Ray file](data.md#x-ray-files) has an X-Ray, the person icon beside the clock where you go to a chapter: its people, places, terms and chapters, as far as you have read. Hold a name on the page and tap Look up to see who it is. Other words go to the dictionary.

Tap the number of a note to read the note over the page, at its foot or at its top. A swipe goes through a long one, and a tap anywhere closes it. Other links go to their place in the book, and Back returns.

Copy EPUB or TXT files to visible folders on the SD card, or add them over Wi-Fi, OPDS, or Calibre. Copy TTF or OTF fonts to `/fonts`; variable fonts are supported.

## Files

The files screen lists what is on the SD card. The icons after Add put more on it: the plug shows the card on a computer, the waves send files over Wi-Fi from a browser or Calibre, the Bluetooth sign takes files from other devices, and the round arrows check for updates of the library and the firmware. In a folder, its name and the way back take their place.

While the Bluetooth screen is open, an Android phone or a computer can send files to Crossguide: share a file, choose Bluetooth, and pair when asked. They are saved in the top folder of the card. iPhones and iPads cannot send files over Bluetooth. Wi-Fi, Bluetooth headphones and the page turner are off meanwhile.

A list that does not fit has pages, with a line under it. The solid part of the line is the page on screen. Swipe or tap an arrow to turn a page, or tap another part of the line to go there. Under each part are its number or, where the list goes by the alphabet, the letters its names start with. A longer list has small dots at an end of the line: tap them, or the solid part, for all the letters or numbers, and tap one to go to it. In the settings, the line has the icons of the sections.

## Audio and recordings

The audio screen shows the picture of what plays, and beside it the microphone, music, audiobooks, podcasts (the tower), and recordings (the tape). Below are where it is, the playback controls, what was heard lately, and the volume. Tap the line to go to that place. Play goes on with the first of the list, which has the dot; a tap on another one plays that. Tap the first one while it plays, or the picture, to open the player with shuffle, repeat, speed, sleep timer, queue, and output. Playback position and library state are kept on the card.

Tap the microphone to record a voice note and the square in its place to end it. Leaving the screen also ends the recording. Dictation is available from supported keyboards when the required `/speech` data is installed; it currently recognizes English and does not add punctuation.

## Maps

Drag to pan: an arrow in the circle where the drag began points to the finger, and when it lifts, an arrow shows how far the map will move until the moved map is drawn. Letting go inside the circle cancels the drag. Zoom with the slider below the map, its + and −, the page keys, or a pinch (one level each). A second finger turns a drag into a pinch. The map opens at its last position; it does not provide GPS location. Add in the map menu puts a marker in the middle of the map. Tap places and markers for their details. The areas menu jumps between installed regions.

Distances and heights are in miles and feet.

A crosshatched tile is missing from the card. Map data must include the OpenStreetMap attribution shown in the areas menu.

### Directions

Directions in the map menu lists the ways saved on the card, as [.route files](directions.md). Hold one to delete it. Crossguide does not look for a way itself and does not know where it is: you check off each turn.

A way opens at the next turn, on a map that is turned so that you go up. The check at the bottom right, or the right page key, crosses the turn off and shows the next one; the left page key goes back. The line at the right is the whole way, with a dot for each turn. Drag along it, or tap the arrows at its ends, to look at other turns without crossing them off. The check is then an arrow back to the next turn.

The icons at the bottom left show the next turn, all turns as a list, or the whole way on the map. In the list, tap the icon of a turn to cross off all turns up to it, or a checked box to take it and those after it back. Tap its name to see it on the map. Home changes between the map and the list.

For a bus or train the line has times in place of distances, and getting on and off are steps of their own.

## Local internet

The cloud in the icon strip opens what the card has of the internet: mail, texts, saved websites, wikis and the dictionary, with one search over all of them, your books and the map. Before you type, it lists new messages, and then what was read last. A search matches titles, including later words in a title, and the senders and subjects of mails. A sum such as `19.5*4` shows its result, and a tap on it goes on in the calculator. Done puts the keyboard away for a longer list, and a tap on the search line brings it back.

The strip of buttons has five groups. The chosen one has a circle; tap it again for everything.

- **Communication**, the paper plane: mails and texts in one list. The square with a pen writes a message: an address sends mail, a name writes a text. The round arrows connect everything that is on.
- **Reference**, the books: the dictionary, the wikis and the saved websites. A search shows the start of each definition; tap a word to read all of it.
- **Calculator**
- **Sources**: everything there is. The box says if a source is part of the search over all, and its name chooses it. Saved has your bookmarked articles, pages and mails.
- **Connections**, the three joined boxes: where mail and the rest come from.

The cloud says how things are: a dot for unread messages, an arrow up while the reader is connected, and an arrow down while something comes in. The reader turns Wi-Fi off after each job, so most of the time it is the plain cloud.

### Books and the map

Books are found by title and author.

On the map, the search finds your markers, cities, towns and villages, and named places such as stations, pharmacies and peaks. Streets, hamlets and the parts of a town are not in it. Those nearest to where the map was last come first, and with a large map more are added while it goes on. A tap opens the map there.

### Connections

The connections are in text files in the folder `/connections` on the card. All of them are read, and listed with their connections. The plus makes a new connection on the reader. It goes into `device.ini` unless you name another file. You can also [write a file on a computer](data.md#connections) and copy it to the folder.

The box of a connection turns it on and off, and the box of a file all that is in it. The mails of an address that is off stay on the card, and are listed again once it is on. Tap a connection for its details: when it was last connected, what it got, and what went wrong. The round arrows connect everything that is on, and in the details only that one.

A server can bring texts, websites, wikis and mails. It answers with [a zip file](data.md#what-a-server-answers), which the reader unpacks onto the card, over the files that are there. It downloads the whole zip each time. A reply to a mail from a server goes out from your first mail address that is on.

### Mail

Mail needs an address and an app password, which most services make in their security settings: [Gmail](https://myaccount.google.com/apppasswords), [Yahoo](https://login.yahoo.com/account/security), [Fastmail](https://app.fastmail.com/settings/security). Add both under [Connections](#connections). Several addresses can be on at once: their mails are in one list, a mail says which address it came to, and a reply goes out from that one. For a new message, the row From chooses the address. Other addresses work if their servers are called `imap.` and `smtp.` with the address's domain, on ports 993 and 465. Outlook.com and Hotmail do not allow app passwords and do not work. iCloud mail can be read, but not sent.

The reader does not look for new mail by itself. It keeps the newest 100 mails of each inbox and those you bookmark, as text without pictures or attachments. A mail that was read here is marked as read on the server the next time. The menu of a mail has Reply. A mail that could not be sent goes out with the next one, or with the round arrows.

### Texts

Texts are the conversations on the card. The reader has no phone network: a [server](#connections) or something else has to put them there, in the [format of the files](data.md#texts). The reader can't hand the ones you write to a server. They are marked "Not sent yet" until something reads them from the card and sends them.

### Sites

A saved website is a list of pages without menus, pictures and advertising. [Make one](data.md#saved-websites) on a computer from addresses or from pages you have archived.

### Calculator and articles

The calculator keeps the last two sums. Swipe back from the left edge to leave it.

The menu of an article provides sections and bookmarks. Underlined text follows links, and Back returns to the previous article.

## Clock and timers

The battery is also the clock: once the reader knows the time, it is a round clock whose border is solid up to the charge, like a cup, and dotted above it. Tap it, clock or battery, for the clock screen. There the battery shows the percent.

The clock screen has a slider that runs down from now through the next hour. Enter a length with the keys: 40 is 40 minutes, and 1:30 is an hour and a half, with or without the colon. Or drag the slider to the minute it should end, tap it for the nearest five minutes, or use + and -. Play starts the timer. Each timer shows the time that is left, with a line to the time it ends. Tap one to change it the same way, or to stop it; tap its empty place to leave it as it is. Swipe when there are more than three. The three round buttons turn sound, vibration, and flashing on for a timer. In the last hour of a timer the clock has a dot on its border at the minute it ends.

When a timer is up, a bar comes up at the foot of any screen. A touch on it ends the noise, Stop puts it away, and the slider gives more time. The noise ends by itself after five minutes, and the bar stays.

The stopwatch is at the top of the screen. While it runs, its time stands above the icon of the open screen.

Tap the time to set it: enter it with the keys, choose am or pm, and tap Done. The two arrows beside it get it over Wi-Fi.

While a timer runs, the reader does not turn off fully: the power button puts only the screen to sleep, and the timer wakes it. This takes more battery than sleep.

## Tools and power

Tools has every setting in one list, in pages for the system, display, controls, library, network, and audio settings. The line at the bottom has an icon for each of these. Quick settings show the [clock](#clock-and-timers), and provide a sun that turns both lights on at the same brightness or all off, a button and a brightness slider for the warm and the cool light on their own, and inversion. Wi-Fi, Bluetooth headphones, and the Bluetooth page turner turn on and off by themselves with what needs them. While one of them is on, quick settings have a line that says what uses it and when it goes off, with an X that turns it off now. The page turner is switched on for good under Network. Each time the reader joins a Wi-Fi network, it gets the time from an NTP server and the time zone from ip-api.com, which sees the public address of the network. Auto warmth starts to work after the first time.

The power button sleeps the device while preserving the displayed page and interface state. Hold it to wake the Metalio. Network jobs, active recordings, and incomplete internet results are not resumed after sleep.

## Updates and problems

The round arrows on the files screen check for updates: they fetch the changed files of your [library](library.md), if you have set one up, and then new firmware. The reader restarts when it has installed firmware. Cancel stops the library part; the next update goes on from there.

Tools > System > SD card firmware update installs a `.bin` file from the card. Firmware can also be replaced by building and uploading from a computer; this does not erase the SD card.

After a crash, the firmware writes `crash_report.txt` to the SD card. If the device repeatedly restarts, reflash a known-good image before changing the card's books or media.
