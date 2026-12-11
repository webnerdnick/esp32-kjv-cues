// Tokenizing and stemming shared by the verse index and the transcript side,
// so "loveth", "loved" and "loving" all meet at the same stem.

export const SUFFIXES = ['eth', 'est', 'ing', 'edst', 'ed', 'es', 's']

export function stem(word: string): string {
  let w = word
  for (const suffix of SUFFIXES) {
    if (!w.endsWith(suffix) || w.length - suffix.length < 3) continue
    // "bless" / "blesseth": don't peel the s off a double s.
    if (suffix === 's' && w.endsWith('ss')) continue
    w = w.slice(0, -suffix.length)
    break
  }
  if (w.endsWith('y')) w = w.slice(0, -1) + 'i'
  if (w.endsWith('e') && w.length > 3) w = w.slice(0, -1)
  // "running" → "runn" → "run"
  if (w.length > 3 && w[w.length - 1] === w[w.length - 2] && !/[ls]/.test(w[w.length - 1])) w = w.slice(0, -1)
  return w
}

// Function words in both modern speech and KJV English, plus conversational filler.
export const STOPWORDS = new Set(
  `a about above after again against all also am an and any are aren as at be because been before being
  below between both but by can could did didn do does doesn doing don down during each even ever every few for
  from further get gets getting got gonna gotta had has have having he her here hers herself him himself his how
  i if in into is isn it its itself just know kind let like lot lots maybe me mean might more most much must my
  myself no nor not now of off oh ok okay on once one only or other our ours ourselves out over own pretty
  probably really right said say says saying see so some something stuff such sure than that the their theirs them
  themselves then there these they thing things think this those though through to too um uh under until up
  us very wanna want was wasn way we well went were weren what when where which while who whom why will with
  won would yeah yes yet you your yours yourself yourselves actually anyway basically guess literally going
  come came go goes thee thou thy thine ye hath hast doth dost unto shall shalt saith art wilt upon also
  thereof therefore wherefore lest neither nay yea hither thither whither verily behold`.split(/\s+/),
)

export function tokenize(text: string): string[] {
  return text.toLowerCase().replace(/'s\b/g, '').match(/[a-z]+/g) ?? []
}

/** Content-word stems, stopwords removed. */
export function terms(text: string): string[] {
  const out: string[] = []
  for (const word of tokenize(text)) {
    if (word.length < 3 || STOPWORDS.has(word)) continue
    out.push(stem(word))
  }
  return out
}
