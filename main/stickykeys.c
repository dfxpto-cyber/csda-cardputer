#include "stickykeys.h"

void sticky_init(sticky_t *s, uint8_t lockable, bool enabled)
{
	*s = (sticky_t){ .lockable = lockable, .enabled = enabled };
}

void sticky_enable(sticky_t *s, bool on)
{
	s->enabled = on;
	s->latched = s->locked = s->armed = 0;
}

void sticky_mod_down(sticky_t *s, uint8_t bit)
{
	s->held |= bit;
	s->armed |= bit;
}

sticky_change_t sticky_mod_up(sticky_t *s, uint8_t bit)
{
	bool tap = s->armed & bit;
	s->held &= ~bit;
	s->armed &= ~bit;
	if (!tap || !s->enabled)
		return STICKY_NONE;
	if (s->locked & bit) {
		s->locked &= ~bit;
		return STICKY_OFF;
	}
	if (s->latched & bit) {
		s->latched &= ~bit;
		if (s->lockable & bit) {
			s->locked |= bit;
			return STICKY_LOCKED;
		}
		return STICKY_OFF;
	}
	s->latched |= bit;
	return STICKY_LATCHED;
}

uint8_t sticky_key(sticky_t *s)
{
	uint8_t m = s->held | s->latched | s->locked;
	s->latched = 0;
	s->armed = 0; /* modificadores em baixo foram usados em conjunto */
	return m;
}

sticky_change_t sticky_state(const sticky_t *s, uint8_t bit)
{
	if (s->locked & bit) return STICKY_LOCKED;
	if (s->latched & bit) return STICKY_LATCHED;
	return STICKY_OFF;
}
