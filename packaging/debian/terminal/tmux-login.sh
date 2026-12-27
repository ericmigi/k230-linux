# Sign-ins on the Cyberdeck's own screen share one tmux session. Leaving it, or tmux failing, gives
# a plain shell. Join it over SSH with `tmux attach`.
case $- in
    *i*)
        if [ "$(tty)" = /dev/tty1 ] && [ -z "${TMUX:-}" ] && command -v tmux >/dev/null; then
            tmux new-session -A -s main
        fi
        ;;
esac
