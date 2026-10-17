// The 66 books of the KJV in canonical order. Index matches public/kjv.json.
//
// `aliases` are lowercase forms people say or speech-to-text writes. Numbered
// books get their "first/1st/I" variants generated in `bookAliases()`, so only
// the bare name goes here.

export interface BookInfo {
  name: string
  /** Short form for the cramped glasses header. */
  short: string
  aliases: string[]
}

export const BOOKS: BookInfo[] = [
  { name: 'Genesis', short: 'Gen', aliases: ['genesis', 'gen'] },
  { name: 'Exodus', short: 'Exod', aliases: ['exodus', 'exod'] },
  { name: 'Leviticus', short: 'Lev', aliases: ['leviticus', 'lev'] },
  { name: 'Numbers', short: 'Num', aliases: ['numbers'] },
  { name: 'Deuteronomy', short: 'Deut', aliases: ['deuteronomy', 'deut'] },
  { name: 'Joshua', short: 'Josh', aliases: ['joshua', 'josh'] },
  { name: 'Judges', short: 'Judg', aliases: ['judges'] },
  { name: 'Ruth', short: 'Ruth', aliases: ['ruth'] },
  { name: '1 Samuel', short: '1 Sam', aliases: ['samuel'] },
  { name: '2 Samuel', short: '2 Sam', aliases: ['samuel'] },
  { name: '1 Kings', short: '1 Kgs', aliases: ['kings'] },
  { name: '2 Kings', short: '2 Kgs', aliases: ['kings'] },
  { name: '1 Chronicles', short: '1 Chr', aliases: ['chronicles'] },
  { name: '2 Chronicles', short: '2 Chr', aliases: ['chronicles'] },
  { name: 'Ezra', short: 'Ezra', aliases: ['ezra'] },
  { name: 'Nehemiah', short: 'Neh', aliases: ['nehemiah'] },
  { name: 'Esther', short: 'Esth', aliases: ['esther'] },
  { name: 'Job', short: 'Job', aliases: ['job'] },
  { name: 'Psalms', short: 'Ps', aliases: ['psalms', 'psalm', 'psalter'] },
  { name: 'Proverbs', short: 'Prov', aliases: ['proverbs', 'proverb', 'prov'] },
  { name: 'Ecclesiastes', short: 'Eccl', aliases: ['ecclesiastes', 'eccles', 'eccl'] },
  { name: 'Song of Solomon', short: 'Song', aliases: ['song of solomon', 'song of songs', 'songs of solomon', 'canticles'] },
  { name: 'Isaiah', short: 'Isa', aliases: ['isaiah', 'isa'] },
  { name: 'Jeremiah', short: 'Jer', aliases: ['jeremiah', 'jer'] },
  { name: 'Lamentations', short: 'Lam', aliases: ['lamentations', 'lam'] },
  { name: 'Ezekiel', short: 'Ezek', aliases: ['ezekiel', 'ezek'] },
  { name: 'Daniel', short: 'Dan', aliases: ['daniel'] },
  { name: 'Hosea', short: 'Hos', aliases: ['hosea'] },
  { name: 'Joel', short: 'Joel', aliases: ['joel'] },
  { name: 'Amos', short: 'Amos', aliases: ['amos'] },
  { name: 'Obadiah', short: 'Obad', aliases: ['obadiah'] },
  { name: 'Jonah', short: 'Jonah', aliases: ['jonah'] },
  { name: 'Micah', short: 'Mic', aliases: ['micah'] },
  { name: 'Nahum', short: 'Nah', aliases: ['nahum'] },
  { name: 'Habakkuk', short: 'Hab', aliases: ['habakkuk'] },
  { name: 'Zephaniah', short: 'Zeph', aliases: ['zephaniah'] },
  { name: 'Haggai', short: 'Hag', aliases: ['haggai'] },
  { name: 'Zechariah', short: 'Zech', aliases: ['zechariah'] },
  { name: 'Malachi', short: 'Mal', aliases: ['malachi'] },
  { name: 'Matthew', short: 'Matt', aliases: ['matthew', 'matt'] },
  { name: 'Mark', short: 'Mark', aliases: ['mark'] },
  { name: 'Luke', short: 'Luke', aliases: ['luke'] },
  { name: 'John', short: 'John', aliases: ['john'] },
  { name: 'Acts', short: 'Acts', aliases: ['acts', 'acts of the apostles'] },
  { name: 'Romans', short: 'Rom', aliases: ['romans', 'rom'] },
  { name: '1 Corinthians', short: '1 Cor', aliases: ['corinthians', 'cor'] },
  { name: '2 Corinthians', short: '2 Cor', aliases: ['corinthians', 'cor'] },
  { name: 'Galatians', short: 'Gal', aliases: ['galatians', 'gal'] },
  { name: 'Ephesians', short: 'Eph', aliases: ['ephesians', 'eph'] },
  { name: 'Philippians', short: 'Phil', aliases: ['philippians', 'phil'] },
  { name: 'Colossians', short: 'Col', aliases: ['colossians', 'col'] },
  { name: '1 Thessalonians', short: '1 Thess', aliases: ['thessalonians', 'thess'] },
  { name: '2 Thessalonians', short: '2 Thess', aliases: ['thessalonians', 'thess'] },
  { name: '1 Timothy', short: '1 Tim', aliases: ['timothy', 'tim'] },
  { name: '2 Timothy', short: '2 Tim', aliases: ['timothy', 'tim'] },
  { name: 'Titus', short: 'Titus', aliases: ['titus'] },
  { name: 'Philemon', short: 'Phlm', aliases: ['philemon'] },
  { name: 'Hebrews', short: 'Heb', aliases: ['hebrews', 'heb'] },
  { name: 'James', short: 'Jas', aliases: ['james'] },
  { name: '1 Peter', short: '1 Pet', aliases: ['peter', 'pet'] },
  { name: '2 Peter', short: '2 Pet', aliases: ['peter', 'pet'] },
  { name: '1 John', short: '1 John', aliases: ['john'] },
  { name: '2 John', short: '2 John', aliases: ['john'] },
  { name: '3 John', short: '3 John', aliases: ['john'] },
  { name: 'Jude', short: 'Jude', aliases: ['jude'] },
  { name: 'Revelation', short: 'Rev', aliases: ['revelation', 'revelations', 'rev', 'the revelation', 'apocalypse'] },
]

const ORDINALS: Record<string, string[]> = {
  '1': ['1', '1st', 'first', 'i'],
  '2': ['2', '2nd', 'second', 'ii'],
  '3': ['3', '3rd', 'third', 'iii'],
}

/** Every lowercase spelling that names a book, mapped to its index. */
export function bookAliases(): Map<string, number> {
  const map = new Map<string, number>()
  BOOKS.forEach((book, index) => {
    const numbered = /^([123]) /.exec(book.name)
    for (const alias of book.aliases) {
      if (numbered) {
        for (const ord of ORDINALS[numbered[1]]) map.set(`${ord} ${alias}`, index)
      } else {
        map.set(alias, index)
      }
    }
    map.set(book.name.toLowerCase(), index)
    map.set(book.short.toLowerCase(), index)
  })
  return map
}

/** Resolve a book name as written by a human or a model, e.g. "1 Cor", "First John". */
export function findBook(name: string): number | null {
  const key = name.toLowerCase().replace(/\./g, '').replace(/\s+/g, ' ').trim()
  return ALIASES.get(key) ?? null
}

const ALIASES = bookAliases()
