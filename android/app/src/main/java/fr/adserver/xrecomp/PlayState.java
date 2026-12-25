package fr.adserver.xrecomp;

/**
 * A game's real state (docs/android/app-shell.md « Real state of a game »): not only whether it is prepared
 * ({@link GameState}), but whether it plays, from what the device saw of it ({@link PlayEvidence}). Pure.
 */
enum PlayState {
    READY(R.string.PLAY_READY),
    PREPARING(R.string.PLAY_PREPARING),
    TO_PREPARE(R.string.PLAY_TO_PREPARE),
    /** It starts, but shows nothing, does not answer, or was only seen that far. */
    BOOTS_ONLY(R.string.PLAY_BOOTS_ONLY),
    BROKEN(R.string.PLAY_BROKEN),
    /** Its files are not where they were. */
    FILES_MISSING(R.string.PLAY_FILES_MISSING);

    final int label;

    PlayState(int label) {
        this.label = label;
    }

    /** This long on screen in one session: the game plays, whatever an older check said. */
    static final long PLAYED_MS = 10 * 60_000L;
    /** This many starts in a row that crashed at once: it does not work. */
    static final int CRASHES = 2;

    /** The state, and whether it was seen (a check or a session) or only supposed (prepared, never tried). */
    static final class Seen {
        final PlayState state;
        final boolean tried;

        Seen(PlayState state, boolean tried) {
            this.state = state;
            this.tried = tried;
        }

        /** « Ready · not tried yet » says it is not known to play. */
        int label() {
            return state == READY && !tried ? R.string.PLAY_READY_UNTRIED : state.label;
        }
    }

    /**
     * The state of a game from its chip and its evidence. preparedAt: when its pack was made (0: unknown); evidence from
     * before is about another build, so a bad grade or a crash from then no longer counts.
     */
    static Seen of(GameState.Chip chip, PlayEvidence.Of e, long preparedAt) {
        switch (chip) {
        case PREPARING:
        case QUEUED:
        case IMPORTING:
        case DOWNLOADING:
            return new Seen(PREPARING, true);
        case NEEDS_PREPARING:
        case PREPARE_FAILED:
        case PACK_INVALID:
        case NOT_IMPORTED:
        case NEEDS_COPYING:
        case ON_NETWORK:
            return new Seen(TO_PREPARE, true);
        case NOT_PLAYABLE_YET:
            return new Seen(BROKEN, true);
        case READY:
        case RUNNING:
            return played(e == null ? PlayEvidence.NONE : e, preparedAt);
        default:
            return new Seen(FILES_MISSING, true);
        }
    }

    private static Seen played(PlayEvidence.Of e, long preparedAt) {
        // The newest fact wins: crashes at the start, a real session, a check's grade.
        boolean crashes = e.earlyCrashes >= CRASHES && e.crashAt >= preparedAt;
        if (crashes && e.crashAt >= e.stageAt)
            return new Seen(BROKEN, true);
        if (e.longestMs >= PLAYED_MS && e.longestAt >= preparedAt)
            return new Seen(READY, true);
        if (!e.stage.isEmpty() && e.stageAt >= preparedAt) {
            switch (e.stage) {
            case "sustained":
            case "responsive":
                return new Seen(READY, true);
            case "renders":
            case "boots":
                return new Seen(BOOTS_ONLY, true);
            default:
                return new Seen(BROKEN, true);
            }
        }
        // A shorter session that did not crash: it was tried, and nothing says it fails.
        boolean tried = e.longestMs >= PlayEvidence.EARLY_MS && e.longestAt >= preparedAt;
        return new Seen(READY, tried);
    }

    /** The state's colour (a shape and a word always go with it). */
    int color() {
        switch (this) {
        case READY:
            return Theme.OK;
        case BROKEN:
        case FILES_MISSING:
            return Theme.ERROR;
        default:
            return Theme.WARN;
        }
    }
}
