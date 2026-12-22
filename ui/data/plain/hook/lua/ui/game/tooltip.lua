-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A tooltip with its texts given instead of looked up (the plain tooltip has one width: a wish for another is passed over).
function AddControlTooltipManual(control, title, text, delay, width)
    AddControlTooltip(control, { text = title, body = text or '' }, delay)
end
