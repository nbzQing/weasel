-- Only return whole dictionary entries, never an automatically composed
-- sequence of unrelated icons. The host schema still handles ordinary text.
local M = {}
function M.init(env)
    env.lookup = Component.Translator(env.engine, "direct_emoji", "script_translator")
end

function M.func(input, seg, env)
    if not env.lookup or not seg:has_tag("abc") or seg.start ~= 0
        or seg._end ~= #env.engine.context.input then return end
    local matches = env.lookup:query(input, seg)
    if not matches then return end
    for cand in matches:iter() do
        if cand.start == seg.start and cand._end == seg._end
            and cand.type == "phrase" then
            yield(cand)
        end
    end
end

function M.fini(env)
    env.lookup = nil
end
return M
