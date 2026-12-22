-- FA Remastered without FAF (ours; ui/data/plain, see its README.md): loaded only where FAF's files are not there.
-- A length of the layout in the screen's pixels, and back (the game keeps the factor in this file's pixelScaleFactor).
function ScaleNumber(length)
    return math.floor(length * pixelScaleFactor + 0.5)
end

function InvScaleNumber(pixels)
    return pixels / pixelScaleFactor
end
