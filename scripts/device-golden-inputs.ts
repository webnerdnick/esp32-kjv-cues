// Inputs for the engine golden vectors (see build-device-golden.ts). Written
// to poke at the corners of the hand-written C++ matchers: number words,
// reference shapes, ranges, overlapping patterns, topic triggers and search.

export const SPOKEN: string[] = [
  'turn with me to John 3:16',
  'John three sixteen',
  'John chapter three verse sixteen',
  'first Corinthians thirteen verses four through seven',
  '1st Corinthians 13:4-7 and then Romans 8:28',
  'Psalm twenty three',
  'psalms one hundred nineteen verse one hundred five',
  'Psalm 119 verse 105',
  'Romans chapter 8',
  'Romans 8',
  'Romans eight twenty eight',
  'Genesis 1 1 through 3',
  'Matthew 5:3 to 12',
  'Matthew 5:3 thru 5',
  'Matthew 5:3–9',
  'Philippians 4 v 6',
  'Philippians 4, verses 6 to 7',
  'Phil 4:13',
  'second Timothy three sixteen and seventeen',
  'Jude 1:3',
  'Jude three',
  'John 1:1 and John 1:1 again',
  'Job 38:4 is where God answers',
  'Mark my words, Acts 2:38',
  'Song of Solomon 2:4',
  'Revelation twenty one four',
  'Hebrews 11 1',
  'Isaiah 40:31 or Isaiah 41:10',
  'John 3:99 does not exist',
  'Jonah 5:1 is not a chapter',
  'three John 4',
  'the constructor said John three sixteen',
  'twenty one people read Luke 15',
  'ninety nine sheep and one lost',
  'Ezekiel 37 verse 4 through 14',
  'Psalm 23 and Psalm 91:1',
  'Genesis 50:26',
  // Speech-to-text puts a comma after the book when there's a pause.
  'Romans, chapter six, verse four.',
  'Romans, chapter 6.',
  'Romans, 6:4',
  'I read a Psalm, 23 times',
  'Romans, 8 verse 28',
  'Romans chapter six and verse four',
  'I have been so stressed about money and paying the bills',
  'my dad passed away last week and I am grieving',
  'I can’t forgive him for what he did, the bitterness and resentment',
  'feeling anxious and worried, so much anxiety',
  'we are getting married next month, wedding plans',
  'I feel lonely and alone',
  'the Lord is my shepherd I shall not want he maketh me to lie down in green pastures',
  'for God so loved the world that he gave his only begotten son',
  'love is patient love is kind it does not envy it does not boast',
  'blessed are the poor in spirit for theirs is the kingdom of heaven',
  'the wages of sin is death but the gift of God is eternal life',
  'faith hope and charity but the greatest of these is charity',
  'hello how are you today the weather is fine',
  '',
]

const MIN = 60_000

// [ms, segment] steps, each list run through a fresh engine.
export const SCENARIOS: [number, string][][] = [
  // Mentions, repeat suppression and re-citing after the window.
  [
    [0, 'open your Bibles to John 3:16'],
    [10_000, 'again John 3:16'],
    [2 * MIN + 1, 'John 3:16 one more time'],
    [2 * MIN + 2, 'and Romans 8:28 and Romans 8:28 and Jeremiah 29:11'],
    [3 * MIN, 'Psalm twenty three'],
  ],
  // Topics: local gap, cooldown, moving to the next ref.
  [
    [0, 'I have been so stressed and anxious about money'],
    [5_000, 'really anxious, worried about everything'],
    [11_000, 'still anxious honestly'],
    [30_000, 'my mom passed away and I am grieving'],
    [4 * MIN, 'anxious again today'],
    [8 * MIN, 'anxious again, so worried'],
  ],
  // Search: needs 25 new words and a 20 s gap.
  [
    [0, 'the Lord is my shepherd I shall not want'],
    [5_000, 'he maketh me to lie down in green pastures he leadeth me beside the still waters'],
    [30_000, 'he restoreth my soul he leadeth me in the paths of righteousness for his name sake'],
    [60_000, 'yea though I walk through the valley of the shadow of death I will fear no evil for thou art with me'],
    [90_000, 'thy rod and thy staff they comfort me thou preparest a table before me in the presence of mine enemies'],
    [120_000, 'thou anointest my head with oil my cup runneth over surely goodness and mercy shall follow me'],
  ],
  // Mixed, with a long transcript so the search window and segment trimming kick in.
  [
    ...Array.from({ length: 230 }, (_, i): [number, string] => [
      i * 7_000,
      i % 37 === 5
        ? 'like it says in Proverbs 3:5 trust in the Lord'
        : i % 11 === 3
          ? 'and I worry so much, the anxiety is a lot'
          : `segment ${i} we were talking about how the prodigal son came home to his father who ran to meet him and forgave him`,
    ]),
  ],
  // The first live hardware session (2026-12-11), as Soniox heard it.
  [
    [44_226, 'Luke 1:45.'],
    [66_724, "You know, we can talk about God's sovereignty, we can talk about man's."],
    [74_302, 'Free will, or why God and His perfect goodness allows suffering.'],
    [95_239, '"Fear thou not, for I am with thee; be not dismayed."'],
    [97_463, '"For I am thy God."'],
    [106_634, '"For I know the thoughts that I think toward you,'],
    [122_703, 'the thoughts of peace and of evil, not to give you an expected end."'],
    [141_223, 'Luke 1:27.'],
  ],
  // Quotes, short and long, with small talk between.
  [
    [0, 'the peace of God which passeth all understanding shall keep your hearts'],
    [15_000, 'trust in the Lord with all thine heart and lean not unto thine own understanding'],
    [20_000, 'in the beginning God created the heaven and the earth'],
    [40_000, 'in the beginning God created the heaven and the earth'],
    [60_000, 'so yeah the traffic was terrible this morning and I spilled coffee on my shirt'],
    [90_000, 'be careful for nothing but in every thing by prayer and supplication with thanksgiving'],
  ],
]

// Written references, as Claude returns them (parseRef).
export const WRITTEN: string[] = [
  'Phil 4:6-7',
  '1 John 1:9',
  'First Corinthians 13:4',
  'Psalm 23:1',
  'Psalms 23',
  'Song of Solomon 2:4',
  'Rev. 22:21',
  'II Kings 2:11',
  'iii john 1:4',
  'John 3:16–18',
  '  John   3 : 16  ',
  'Jhn 3:16',
  'John 3:1600',
  'John 1234:5',
  'Genesis 1:1-',
  '1 Cor 13:4 - 7',
  'Gen 1:1a',
  'Job 38:4',
  'Ecc 3:1',
  'Ecclesiastes 3:1-8',
  '2nd Timothy 3:16',
  'Matthew 5:3-12',
]

export type ScriptedReply = { reference: string; reason: string }[] | 'error' | undefined

// Claude-mode scenarios: [ms, segment, what the fake Claude answers if asked].
export const CLAUDE_SCENARIOS: [number, string, ScriptedReply][][] = [
  [
    [0, 'so we were talking about how hard it has been since my brother and I stopped speaking to each other', [
      { reference: 'Matthew 5:24', reason: 'Reconcile with your brother first' },
      { reference: 'Bogus 1:1', reason: 'Not a real book' },
      { reference: 'Proverbs 18:19', reason: 'An offended brother' },
    ]],
    [5_000, 'turn to John 3:16', undefined],
    [10_000, 'and I really want to fix things with him before the holidays come around this year honestly', undefined],
    [25_000, 'he said he forgave me but I am not sure he meant it at all', [
      { reference: 'Matthew 5:24', reason: 'Shown already' },
      { reference: 'Ephesians 4:32', reason: 'Forgiving one another' },
    ]],
    [50_000, 'I keep worrying about money and the bills and whether we can pay rent this month or not', 'error'],
    [55_000, 'still so anxious about money honestly', undefined],
    [200_000, 'okay so anyway we should pray about all of this together tonight before we go to bed', [
      { reference: 'Phil 4:6-7', reason: 'Pray instead of worrying' },
      { reference: 'Psalm 119:1-20', reason: 'Too long a range' },
    ]],
    [230_000, 'what does it say in first Corinthians 13', undefined],
    [260_000, 'yeah the weather is nice today and the kids are at school so we have some quiet time', []],
  ],
]
