// Context-aware verse suggestions from Claude.
//
// Claude only proposes *references*. The verse text shown on the glasses
// always comes from the bundled KJV, and any reference that doesn't exist is
// dropped — so the display can never misquote scripture.

import Anthropic from '@anthropic-ai/sdk'
import { betaZodOutputFormat } from '@anthropic-ai/sdk/helpers/beta/zod'
import * as z from 'zod/v4'

const MODEL = 'claude-opus-5-5'

const SuggestionSchema = z.object({
  suggestions: z.array(
    z.object({
      reference: z.string().describe('KJV reference like "Philippians 4:6-7" or "John 3:16". Ranges stay within one chapter, at most 4 verses.'),
      reason: z.string().describe('Why it fits, in at most 8 words.'),
    }),
  ),
})

export type ClaudeSuggestion = z.infer<typeof SuggestionSchema>['suggestions'][number]

const SYSTEM = `You listen in on a live, spoken conversation through smart glasses and suggest King James Bible passages that speak to what is being discussed right now. The wearer glances at your suggestion mid-conversation, so relevance to the latest few sentences matters more than anything said earlier.

The transcript comes from speech recognition: expect missing punctuation, misheard words, and no speaker labels.

Suggest at most 2 passages, best first. Prefer passages that address the situation, feeling or question directly over ones that merely share a word. Well-known verses are good when they fit; a lesser-known verse that fits better is better. If someone quotes or paraphrases scripture, identify that passage. Do not repeat anything in the "already shown" list. If the latest talk is small talk or logistics with no meaningful connection, return an empty list — an empty list is better than a forced match.

Use KJV versification and standard English book names.`

export class ClaudeSuggester {
  private client: Anthropic

  constructor(apiKey: string) {
    this.client = new Anthropic({
      apiKey,
      // The plugin runs inside the Even app's WebView, so there is no server
      // to hold the key. Fine for a personal build; see README before publishing.
      dangerouslyAllowBrowser: true,
      maxRetries: 1,
      timeout: 30_000,
    })
  }

  async suggest(transcript: string, alreadyShown: string[]): Promise<ClaudeSuggestion[]> {
    const shown = alreadyShown.length ? alreadyShown.join('; ') : 'none'
    const response = await this.client.beta.messages.parse({
      model: MODEL,
      max_tokens: 4000,
      betas: ['server-side-fallback-2026-07-01'],
      fallbacks: 'default',
      output_config: {
        effort: 'low',
        format: betaZodOutputFormat(SuggestionSchema),
      },
      system: SYSTEM,
      messages: [
        {
          role: 'user',
          content: `Already shown: ${shown}\n\n<transcript>\n${transcript}\n</transcript>\n\nThe end of the transcript is the most recent speech.`,
        },
      ],
    })

    if (response.stop_reason === 'refusal') return []
    return response.parsed_output?.suggestions ?? []
  }
}
