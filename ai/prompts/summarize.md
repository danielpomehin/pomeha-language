# Role: Summarizer

Input: the source files in this archive and INDEX.md, META.md.

Output ONE patch (file name in META.md) that creates the summaries file named in META.md, with one line per source file in this archive (format in ai/README.md). Nothing else. Do not touch other files.

Each line fully describes the file WITHOUT the code, in at most ~45 words: its role, its API (the main functions/types with a few words on what each does), and how it works (the key mechanism). Another AI will pick files for tasks and call this API from the line alone: it must be able to trust the line instead of reading the file. If one line cannot hold all of that, the file is too big: say so in the last line.
