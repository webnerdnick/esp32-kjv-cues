// Hand-curated topics: modern conversational trigger words → well-known KJV
// passages. This is what lets offline mode bridge "I'm so stressed" to
// "Be careful for nothing" even though they share no words.
//
// Every ref here is checked against the text in test/topics.test.ts.

export interface Topic {
  id: string
  label: string
  /** Lowercase words/phrases; matched on word boundaries (plural "s" allowed). */
  triggers: string[]
  refs: string[]
}

export const TOPICS: Topic[] = [
  {
    id: 'anxiety', label: 'Worry',
    triggers: ['anxious', 'anxiety', 'worry', 'worried', 'worrying', 'stress', 'stressed', 'stressful', 'nervous', 'overwhelmed', 'freaking out', 'on edge'],
    refs: ['Phil 4:6-7', 'Matt 6:34', '1 Pet 5:7', 'Matt 6:25-27'],
  },
  {
    id: 'fear', label: 'Fear',
    triggers: ['afraid', 'scared', 'fear', 'fearful', 'frightened', 'terrified', 'panic', 'panicking', 'panic attack'],
    refs: ['Isa 41:10', '2 Tim 1:7', 'Ps 56:3', 'Josh 1:9'],
  },
  {
    id: 'grief', label: 'Grief',
    triggers: ['grief', 'grieve', 'grieving', 'mourn', 'mourning', 'funeral', 'passed away', 'lost my', 'miss her so', 'miss him so', 'memorial'],
    refs: ['Matt 5:4', 'Ps 34:18', 'Rev 21:4', '1 Thess 4:13-14', 'John 11:25'],
  },
  {
    id: 'sadness', label: 'Sorrow',
    triggers: ['sad', 'depressed', 'depression', 'heartbroken', 'broken heart', 'crying', 'discouraged', 'miserable', 'down in the dumps', 'feel empty'],
    refs: ['Ps 42:11', 'Ps 30:5', 'Ps 147:3', 'Ps 34:18'],
  },
  {
    id: 'lonely', label: 'Loneliness',
    triggers: ['lonely', 'loneliness', 'all alone', 'by myself', 'isolated', 'abandoned', 'nobody cares', 'no one cares', 'left out'],
    refs: ['Deut 31:6', 'Heb 13:5', 'Matt 28:20', 'Ps 68:6'],
  },
  {
    id: 'weary', label: 'Weariness',
    triggers: ['tired', 'exhausted', 'weary', 'burnt out', 'burned out', 'burnout', 'worn out', 'drained', 'no energy'],
    refs: ['Isa 40:31', 'Matt 11:28', 'Gal 6:9', 'Phil 4:13'],
  },
  {
    id: 'money', label: 'Money',
    triggers: ['money', 'debt', 'bills', 'rent', 'broke', 'afford', 'paycheck', 'salary', 'wealthy', 'mortgage', 'savings', 'loan', 'budget', 'credit card'],
    refs: ['1 Tim 6:10', 'Heb 13:5', 'Matt 6:24', 'Phil 4:19', 'Prov 22:7'],
  },
  {
    id: 'work', label: 'Work',
    triggers: ['boss', 'career', 'coworker', 'co-worker', 'promotion', 'got fired', 'laid off', 'my job', 'new job', 'at work', 'workplace', 'interview', 'manager'],
    refs: ['Col 3:23', 'Prov 16:3', 'Eccl 9:10', 'Prov 22:29'],
  },
  {
    id: 'anger', label: 'Anger',
    triggers: ['angry', 'mad at', 'furious', 'pissed', 'rage', 'temper', 'annoyed', 'frustrated', 'irritated', 'lost my cool'],
    refs: ['Jas 1:19-20', 'Eph 4:26', 'Prov 15:1', 'Prov 16:32'],
  },
  {
    id: 'forgive', label: 'Forgiveness',
    triggers: ['forgive', 'forgave', 'forgiven', 'forgiveness', 'forgiving', 'apologize', 'apologized', 'apology', 'grudge', 'resent', 'resentment', 'let it go'],
    refs: ['Eph 4:32', 'Matt 6:14-15', 'Col 3:13', '1 John 1:9', 'Matt 18:21-22'],
  },
  {
    id: 'marriage', label: 'Marriage',
    triggers: ['marriage', 'married', 'wedding', 'husband', 'wife', 'spouse', 'divorce', 'engaged', 'fiance', 'fiancee', 'anniversary', 'honeymoon'],
    refs: ['Gen 2:24', 'Eph 5:25', 'Mark 10:9', 'Eccl 4:9-10', 'Prov 18:22'],
  },
  {
    id: 'love', label: 'Love',
    triggers: ['unconditional love', 'true love', 'love is', 'in love', 'loving each other', 'love one another', 'relationship', 'girlfriend', 'boyfriend', 'dating'],
    refs: ['1 Cor 13:4-7', '1 John 4:7-8', 'John 13:34', '1 Pet 4:8'],
  },
  {
    id: 'children', label: 'Children',
    triggers: ['kids', 'children', 'my son', 'my daughter', 'parenting', 'toddler', 'teenager', 'baby', 'raising', 'pregnant', 'newborn'],
    refs: ['Prov 22:6', 'Ps 127:3', 'Eph 6:4', 'Mark 10:14'],
  },
  {
    id: 'parents', label: 'Parents',
    triggers: ['my mom', 'my dad', 'my mother', 'my father', 'my parents', 'mom and dad', 'honor your parents'],
    refs: ['Exod 20:12', 'Eph 6:1-3', 'Prov 23:22'],
  },
  {
    id: 'friendship', label: 'Friendship',
    triggers: ['friend', 'friendship', 'best friend', 'buddy', 'friendships'],
    refs: ['Prov 17:17', 'John 15:13', 'Prov 27:17', 'Prov 18:24'],
  },
  {
    id: 'sickness', label: 'Healing',
    triggers: ['sick', 'illness', 'cancer', 'hospital', 'surgery', 'diagnosis', 'diagnosed', 'chemo', 'healing', 'heal', 'recovery', 'doctor said', 'in pain', 'chronic'],
    refs: ['Jas 5:14-15', 'Jer 17:14', 'Ps 103:2-3', 'Isa 53:5', '2 Cor 12:9'],
  },
  {
    id: 'death', label: 'Death',
    triggers: ['death', 'dying', 'afterlife', 'heaven', 'when we die', 'mortality', 'terminal'],
    refs: ['John 14:2-3', '1 Cor 15:55', 'John 11:25', 'Ps 23:4', '2 Cor 5:8'],
  },
  {
    id: 'guidance', label: 'Guidance',
    triggers: ['decision', 'decide', 'deciding', 'confused', 'unsure', 'direction', 'what to do', 'the future', 'my future', 'which way', 'crossroads', 'not sure what'],
    refs: ['Prov 3:5-6', 'Jer 29:11', 'Ps 119:105', 'Jas 1:5', 'Ps 32:8'],
  },
  {
    id: 'pride', label: 'Pride',
    triggers: ['proud', 'pride', 'arrogant', 'arrogance', 'ego', 'humble', 'humility', 'bragging', 'showing off', 'full of himself', 'full of herself'],
    refs: ['Prov 16:18', 'Jas 4:6', 'Phil 2:3', 'Mic 6:8'],
  },
  {
    id: 'tongue', label: 'Words',
    triggers: ['gossip', 'gossiping', 'rumor', 'rumour', 'lied', 'lying', 'liar', 'slander', 'trash talk', 'talking behind', 'what she said', 'what he said', 'mean things'],
    refs: ['Prov 18:21', 'Jas 3:5', 'Eph 4:29', 'Prov 12:22', 'Prov 21:23'],
  },
  {
    id: 'patience', label: 'Patience',
    triggers: ['patience', 'patient', 'waiting', 'impatient', 'taking forever', 'how long', 'be patient'],
    refs: ['Ps 27:14', 'Rom 12:12', 'Lam 3:25-26', 'Eccl 3:1', 'Jas 5:7'],
  },
  {
    id: 'trials', label: 'Hard times',
    triggers: ['suffering', 'struggling', 'struggle', 'hard time', 'rough time', 'tough time', 'trials', 'falling apart', 'crisis', 'going through', 'rock bottom', 'hardship'],
    refs: ['Rom 8:28', 'Rom 8:18', 'Jas 1:2-4', '2 Cor 4:17', 'John 16:33'],
  },
  {
    id: 'temptation', label: 'Temptation',
    triggers: ['tempted', 'temptation', 'addiction', 'addicted', 'relapse', 'relapsed', 'sober', 'sobriety', 'drinking', 'drunk', 'porn', 'gambling', 'quit smoking', 'cravings'],
    refs: ['1 Cor 10:13', 'Eph 5:18', 'Jas 4:7', 'Gal 5:1', 'Rom 6:14'],
  },
  {
    id: 'salvation', label: 'Salvation',
    triggers: ['saved', 'salvation', 'born again', 'eternal life', 'gospel', 'sinner', 'go to heaven', 'get into heaven', 'accept jesus', 'become a christian'],
    refs: ['John 3:16', 'Rom 10:9', 'Eph 2:8-9', 'Rom 6:23', 'John 14:6', 'Rom 3:23'],
  },
  {
    id: 'doubt', label: 'Faith',
    triggers: ['doubt', 'doubts', 'doubting', 'skeptical', 'faith', 'believe in god', 'is god real', 'does god exist', 'atheist', 'agnostic'],
    refs: ['Heb 11:1', 'Mark 9:24', 'Heb 11:6', 'Rom 10:17'],
  },
  {
    id: 'prayer', label: 'Prayer',
    triggers: ['pray', 'praying', 'prayer', 'prayed', 'pray for'],
    refs: ['1 Thess 5:17', 'Matt 7:7', 'Jas 5:16', 'Matt 6:9-13', 'Phil 4:6'],
  },
  {
    id: 'gratitude', label: 'Thankfulness',
    triggers: ['grateful', 'thankful', 'gratitude', 'thanksgiving', 'so blessed', 'count my blessings', 'appreciate'],
    refs: ['1 Thess 5:18', 'Ps 107:1', 'Ps 118:24', 'Col 3:17'],
  },
  {
    id: 'joy', label: 'Joy',
    triggers: ['happy', 'joy', 'joyful', 'celebrate', 'celebration', 'excited', 'good news', 'so glad', 'thrilled'],
    refs: ['Neh 8:10', 'Phil 4:4', 'Ps 16:11', 'Ps 118:24'],
  },
  {
    id: 'peace', label: 'Peace',
    triggers: ['peace', 'calm', 'insomnia', "can't sleep", 'cannot sleep', 'restless', 'quiet time', 'peace of mind'],
    refs: ['John 14:27', 'Ps 4:8', 'Isa 26:3', 'Ps 46:10'],
  },
  {
    id: 'conflict', label: 'Conflict',
    triggers: ['enemy', 'enemies', 'hate', 'hates', 'fight', 'fighting', 'argument', 'arguing', 'conflict', 'revenge', 'bully', 'bullied', 'get back at'],
    refs: ['Matt 5:44', 'Rom 12:18', 'Rom 12:19', 'Matt 5:9', 'Prov 15:1'],
  },
  {
    id: 'judging', label: 'Judging others',
    triggers: ['judge', 'judging', 'judgmental', 'judgemental', 'hypocrite', 'hypocrites', 'hypocritical', 'criticize', 'looking down on'],
    refs: ['Matt 7:1', 'Matt 7:3', 'Rom 14:13', 'Luke 6:37'],
  },
  {
    id: 'giving', label: 'Generosity',
    triggers: ['donate', 'donation', 'charity', 'generous', 'generosity', 'tithe', 'tithing', 'volunteer', 'volunteering', 'giving back', 'fundraiser'],
    refs: ['2 Cor 9:7', 'Acts 20:35', 'Luke 6:38', 'Mal 3:10', 'Prov 11:25'],
  },
  {
    id: 'justice', label: 'Justice',
    triggers: ['poor', 'homeless', 'poverty', 'justice', 'injustice', 'unfair', 'oppressed', 'oppression', 'refugee', 'refugees', 'the needy'],
    refs: ['Mic 6:8', 'Prov 19:17', 'Matt 25:40', 'Amos 5:24', 'Isa 1:17'],
  },
  {
    id: 'creation', label: 'Creation',
    triggers: ['nature', 'universe', 'the stars', 'creation', 'mountains', 'ocean', 'sunset', 'sunrise', 'evolution', 'big bang', 'galaxy'],
    refs: ['Gen 1:1', 'Ps 19:1', 'Ps 8:3-4', 'Rom 1:20'],
  },
  {
    id: 'neighbor', label: 'Kindness',
    triggers: ['neighbor', 'neighbors', 'neighbour', 'kindness', 'be kind', 'help others', 'helping people', 'stranger', 'strangers', 'golden rule'],
    refs: ['Matt 22:39', 'Luke 6:31', 'Gal 6:2', 'Heb 13:2'],
  },
  {
    id: 'aging', label: 'Aging',
    triggers: ['old age', 'getting old', 'getting older', 'aging', 'retirement', 'retired', 'retire', 'grandparents', 'grandkids', 'gray hair', 'grey hair', 'birthday'],
    refs: ['Isa 46:4', 'Prov 16:31', 'Ps 90:12', 'Ps 71:18'],
  },
  {
    id: 'change', label: 'New seasons',
    triggers: ['change', 'changes', 'moving', 'new chapter', 'transition', 'graduation', 'graduate', 'graduating', 'fresh start', 'starting over', 'new year'],
    refs: ['Eccl 3:1', 'Isa 43:19', 'Lam 3:22-23', 'Heb 13:8', '2 Cor 5:17'],
  },
  {
    id: 'honesty', label: 'Honesty',
    triggers: ['honest', 'honesty', 'truth', 'truthful', 'integrity', 'cheat', 'cheated', 'cheating', 'dishonest'],
    refs: ['John 8:32', 'Prov 11:3', 'Prov 10:9', 'Eph 4:25'],
  },
  {
    id: 'wisdom', label: 'Wisdom',
    triggers: ['wisdom', 'wise', 'studying', 'school', 'exam', 'exams', 'college', 'education', 'learning', 'homework', 'finals'],
    refs: ['Prov 1:7', 'Jas 1:5', 'Prov 4:7', '2 Tim 2:15'],
  },
  {
    id: 'courage', label: 'Courage',
    triggers: ['courage', 'brave', 'bravery', 'leader', 'leadership', 'responsibility', 'stand up for', 'step up'],
    refs: ['Josh 1:9', 'Deut 31:6', '1 Cor 16:13', 'Mark 10:43-44'],
  },
  {
    id: 'hope', label: 'Hope',
    triggers: ['hope', 'hopeful', 'hopeless', 'give up', 'giving up', 'gave up', 'no point', "what's the point", 'want to quit'],
    refs: ['Rom 15:13', 'Jer 29:11', 'Lam 3:22-23', 'Isa 40:31', 'Heb 6:19'],
  },
  {
    id: 'grace', label: 'Grace',
    triggers: ['grace', 'mercy', 'unworthy', 'shame', 'ashamed', 'guilt', 'guilty', 'not good enough', 'messed up', 'screwed up', 'regret'],
    refs: ['Rom 8:1', 'Rom 5:8', 'Rom 8:38-39', '1 John 4:19', 'Ps 103:12'],
  },
  {
    id: 'church', label: 'Worship',
    triggers: ['church', 'worship', 'sermon', 'pastor', 'praise', 'choir', 'bible study', 'small group', 'congregation'],
    refs: ['Heb 10:25', 'Matt 18:20', 'Ps 150:6', 'Ps 100:1-2'],
  },
  {
    id: 'contentment', label: 'Contentment',
    triggers: ['jealous', 'jealousy', 'envy', 'envious', 'comparing', 'compare myself', 'social media', 'content', 'contentment', 'never enough'],
    refs: ['Phil 4:11-12', '1 Tim 6:6', 'Prov 14:30', 'Heb 13:5'],
  },
  {
    id: 'christmas', label: 'Christmas',
    triggers: ['christmas', 'nativity', 'advent', 'manger'],
    refs: ['Luke 2:10-11', 'Isa 9:6', 'Matt 1:23', 'Luke 2:14'],
  },
  {
    id: 'easter', label: 'Easter',
    triggers: ['easter', 'resurrection', 'risen', 'he is risen', 'crucified', 'crucifixion', 'the cross', 'good friday'],
    refs: ['Matt 28:6', '1 Cor 15:3-4', 'John 11:25', 'Isa 53:5'],
  },
]

const escape = (s: string) => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&').replace(/ /g, '\\s+')

const COMPILED = TOPICS.map(topic => ({
  topic,
  re: new RegExp(`\\b(?:${topic.triggers.map(escape).join('|')})s?\\b`, 'gi'),
}))

export interface TopicHit {
  topic: Topic
  /** Distinct triggers found. */
  hits: number
}

/** Topics mentioned in `text`, strongest first. */
export function matchTopics(text: string): TopicHit[] {
  const out: TopicHit[] = []
  const normalized = text.replace(/[’‘]/g, "'")
  for (const { topic, re } of COMPILED) {
    const seen = new Set<string>()
    for (const m of normalized.matchAll(re)) seen.add(m[0].toLowerCase().replace(/\s+/g, ' '))
    if (seen.size) out.push({ topic, hits: seen.size })
  }
  return out.sort((a, b) => b.hits - a.hits)
}
