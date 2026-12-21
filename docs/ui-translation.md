# FA Remastered's own texts in other languages

The game's own texts have their languages already. The texts FA Remastered adds (its options, windows, tips and
messages) are English, and a translation is one plain text file per language: `ui/data/loc/<language>.txt`.
The names are the game's: `cn`, `tw`, `ru`, `de`, `fr`, `es`, `it`, `pl`, `cz`, `tzm`. The game picks the file by the language it
runs in; a text without a translation shows in English.

## Making one

German (`ui/data/loc/de.txt`), Simplified Chinese (`cn.txt`) and Traditional Chinese (`tw.txt`) are complete. No native speaker has
checked the German and the Traditional Chinese yet: corrections are welcome, in any text editor. For another language:

    py ui/tools/loc_texts.py --template ui/data/loc/fr.txt

writes every text with an empty place for yours (never over a file that is there already). Save the file as UTF-8.

    en: Frame Rate
    tr: Bildrate

- `en:` is the English text as the game has it: leave it as it is. `tr:` is yours; empty means English.
- `\n` is a line break, `\\` a backslash.
- `%d`, `%s` and `%.1f` are filled in by the game: keep each one, in the same order. `{words}` too are kept as they are, but may
  change places: `{day} {month} {year}` can become `{year}年{month}{day}日`.
- A per cent sign has a meaning to the game: write the word for it, or the wide form `％`, unless the English has one too.
- Lines that begin with `#` are notes; one above a text stays with it.
- Not sure of a word? Leave a `#` line above it that says so.

After an update of the game:

    py ui/tools/loc_texts.py --update ui/data/loc/de.txt

adds the new texts and keeps your work. A text whose English changed goes back to English; its old translation stands at the
end of the file as a note, to take over from.

## What the game refuses

The file is text and nothing in it is run. A pair is left out, and the log says how many, when the text is not UTF-8, holds
control characters, marks that turn the writing direction, characters that show nothing, a web address or another name with a dot or an @ that the English has not, has other places to
fill in than the English or a `%` it does not have, a backslash before anything but `n` or another backslash, a `<LOC` tag (in
either line), is only blanks, is many times longer than the English, has more than two line breaks more than it, or comes a
second time. The rules are in `ui/user/translation.h`.

## For those who write scripts

A new text of ours goes through `LOC("...")`, or stands where the game's helpers call it for you (a button, a tip, an
option's `title` and `tip`). A sentence with a value in it is one text: `string.format(LOC("%d matches"), n)`, never pieces
put together with `..`, since other languages order their words otherwise. A table whose texts are shown later through `LOC` has
the comment `[texts]` at its brace. `py ui/tools/loc_texts.py --loose` lists strings that look like texts and do not go through
`LOC`; the test `ui/tests/translation_shown.lua` opens our windows and names each word no translation can reach.

Not translated yet: the messages the program itself makes (outside the scripts), the list of news, and the tools for testers.
