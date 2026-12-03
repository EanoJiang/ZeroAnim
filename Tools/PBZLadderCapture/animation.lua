-- Read-only animation queries adapted from the project V6 observer.
local observer={}
local warp_class,warp_library
local montage_settings={}
local function quote(value)
    return '"' .. value:gsub('[%z\1-\31\\"]', function(character)
        if character == "\\" or character == '"' then return "\\" .. character end
        return string.format("\\u%04x", character:byte())
    end) .. '"'
end

local function try(method)
    local ok, value = pcall(method)
    if ok then return value end
end

local function name(object)
    return try(function()
        if object and object:IsValid() then return object:GetFullName() end
    end)
end

local function scalar(value)
    if type(value) == "string" then return quote(value) end
    if type(value) == "boolean" then return tostring(value) end
    if type(value) == "number" and value == value and math.abs(value) < math.huge then
        return tostring(value)
    end
    return "null"
end

local function object(fields)
    local parts = {}
    for key, value in pairs(fields) do parts[#parts + 1] = quote(key) .. ":" .. value end
    table.sort(parts)
    return "{" .. table.concat(parts, ",") .. "}"
end

local function vector(method)
    local point = try(function()
        local value = method()
        if type(value.X) == "number" and type(value.Y) == "number"
            and type(value.Z) == "number" then return {value.X, value.Y, value.Z} end
    end)
    if not point then return "null" end
    return "[" .. scalar(point[1]) .. "," .. scalar(point[2]) .. "," .. scalar(point[3]) .. "]"
end

local function rotation(component)
    local angles = try(function()
        local value = component:K2_GetComponentRotation()
        return {pitch = scalar(value.Pitch), yaw = scalar(value.Yaw), roll = scalar(value.Roll)}
    end)
    return angles and object(angles) or "null"
end

local function transform(value)
    return try(function()
        local position, rotation = value.Translation, value.Rotation
        if type(position.X) ~= "number" or type(rotation.W) ~= "number" then return "null" end
        return object({
            translation_cm = vector(function() return position end),
            rotation_xyzw = "[" .. scalar(rotation.X) .. "," .. scalar(rotation.Y) .. ","
                .. scalar(rotation.Z) .. "," .. scalar(rotation.W) .. "]",
            scale = vector(function() return value.Scale3D end),
        })
    end) or "null"
end

local function array(value, serialize)
    return try(function()
        local rows = {}
        value:ForEach(function(_, entry) rows[#rows + 1] = serialize(entry:get()) end)
        return "[" .. table.concat(rows, ",") .. "]"
    end) or "null"
end

local function weak_name(value)
    return name(value) or name(try(function() return value:Get() end))
end

local function field(owner, key)
    return try(function() return owner[key] end)
end

local function fname(value)
    return try(function() return value:ToString() end)
end

local function property_value(owner, property)
    return try(function()
        local value = owner[property]
        if type(value) == "boolean" or type(value) == "number" or type(value) == "string" then
            return scalar(value)
        end
        if type(value.X) == "number" and type(value.Y) == "number" and type(value.Z) == "number" then
            return vector(function() return value end)
        end
        if type(value.Translation.X) == "number" then
            return object({
                translation = vector(function() return value.Translation end),
                rotation_xyzw = "[" .. scalar(value.Rotation.X) .. "," .. scalar(value.Rotation.Y)
                    .. "," .. scalar(value.Rotation.Z) .. "," .. scalar(value.Rotation.W) .. "]",
            })
        end
    end) or "null"
end

local function post_process_foot_state(mesh, animation)
    local post = try(function() return mesh:GetPostProcessInstance() end)
    return object({
        main_lock_pos_csl = property_value(animation, "LockPosCSL"),
        main_lock_pos_csr = property_value(animation, "LockPosCSR"),
        main_foot_ik_l = property_value(animation, "FootIK L"),
        main_foot_ik_r = property_value(animation, "FootIK R"),
        main_ik_foot_l = property_value(animation, "IKFootL"),
        main_ik_foot_r = property_value(animation, "IKFootR"),
        post_foot_ik_l = property_value(post, "FootIKL"),
        post_foot_ik_r = property_value(post, "FootIKR"),
        post_ik_foot_l = property_value(post, "IKFootL"),
        post_ik_foot_r = property_value(post, "IKFootR"),
        post_unlock_feet_for_walk_turn = property_value(post, "bUnlockFeetForWalkTurn"),
    })
end

local function warp_modifier(modifier)
    return object({
        instance = scalar(name(modifier)),
        animation = scalar(weak_name(field(modifier, "Animation"))),
        target_name = scalar(fname(field(modifier, "WarpTargetName"))),
        start_s = scalar(field(modifier, "StartTime")),
        end_s = scalar(field(modifier, "EndTime")),
        previous_position_s = scalar(field(modifier, "PreviousPosition")),
        current_position_s = scalar(field(modifier, "CurrentPosition")),
        weight_reported_by_modifier = scalar(field(modifier, "Weight")),
        play_rate_reported_by_modifier = scalar(field(modifier, "PlayRate")),
        warp_translation = scalar(field(modifier, "bWarpTranslation")),
        warp_rotation = scalar(field(modifier, "bWarpRotation")),
        ignore_z = scalar(field(modifier, "bIgnoreZAxis")),
        warp_to_feet = scalar(field(modifier, "bWarpToFeetLocation")),
        total_root_motion_within_window = transform(field(modifier, "TotalRootMotionWithinWindow")),
    })
end

local function link_position(entry)
    local value = field(entry, "LinkValue")
    local method = field(entry, "CachedLinkMethod")
    if method == 0 then return value end
    local start = field(entry, "SegmentBeginTime")
    if type(value) ~= "number" or type(start) ~= "number" then return end
    if method == 1 then return start + value end
    local length = field(entry, "SegmentLength")
    if method == 2 and type(length) == "number" then return start + length * value end
end

function observer.asset_notifies(montage)
    return array(field(montage, "Notifies"), function(notify)
        local state = field(notify, "NotifyStateClass")
        local modifier = field(state, "RootMotionModifier")
        local start = link_position(notify)
        local finish = link_position(field(notify, "EndLink"))
        local offset = field(notify, "TriggerTimeOffset")
        local end_offset = field(notify, "EndTriggerTimeOffset")
        return object({
            notify_name = scalar(fname(field(notify, "NotifyName"))),
            state_instance = scalar(name(state)),
            event_instance = scalar(name(field(notify, "Notify"))),
            linked_start_s = scalar(start),
            linked_end_s = scalar(finish),
            trigger_start_s = scalar(type(start) == "number" and type(offset) == "number" and start + offset or nil),
            trigger_end_s = scalar(type(finish) == "number" and type(end_offset) == "number" and finish + end_offset or nil),
            duration_s = scalar(field(notify, "Duration")),
            warp_template = name(modifier) and warp_modifier(modifier) or "null",
        })
    end)
end

function observer.asset_slot_tracks(montage)
    return array(field(montage, "SlotAnimTracks"), function(slot)
        return object({
            slot = scalar(fname(field(slot, "SlotName"))),
            segments = array(field(field(slot, "AnimTrack"), "AnimSegments"), function(segment)
                local animation = field(segment, "AnimReference")
                return object({
                    asset = scalar(name(animation)),
                    start_on_montage_s = scalar(field(segment, "StartPos")),
                    asset_start_s = scalar(field(segment, "AnimStartTime")),
                    asset_end_s = scalar(field(segment, "AnimEndTime")),
                    segment_play_rate = scalar(field(segment, "AnimPlayRate")),
                    loop_count = scalar(field(segment, "LoopingCount")),
                    asset_rate_scale = scalar(field(animation, "RateScale")),
                    asset_notifies = observer.asset_notifies(animation),
                    sync_markers = array(field(animation, "AuthoredSyncMarkers"), function(marker)
                        return object({
                            name = scalar(fname(field(marker, "MarkerName"))),
                            time_s = scalar(field(marker, "Time")),
                        })
                    end),
                })
            end),
        })
    end)
end

function observer.warp_state(pawn)
    if not name(warp_class) then
        warp_class = try(function() return StaticFindObject("/Script/MotionWarping.MotionWarpingComponent") end)
    end
    if not name(warp_class) then return "null" end
    local component = try(function() return pawn:GetComponentByClass(warp_class) end)
    if not name(component) then return "null" end
    return object({
        component = scalar(name(component)),
        targets = array(field(component, "WarpTargets"), function(target)
            return object({
                name = scalar(fname(field(target, "Name"))),
                location_cm = vector(function() return target.Location end),
                location_offset_cm = vector(function() return target.LocationOffset end),
                component = scalar(weak_name(field(target, "Component"))),
                follows_component = scalar(field(target, "bFollowComponent")),
            })
        end),
        modifiers = array(field(component, "Modifiers"), warp_modifier),
    })
end

function observer.asset_root_delta(montage, start_s, end_s)
    if not name(warp_library) then
        warp_library = try(function() return StaticFindObject("/Script/MotionWarping.Default__MotionWarpingUtilities") end)
    end
    if not name(warp_library) then return "null" end
    return transform(try(function() return warp_library:ExtractRootMotionFromAnimation(montage, start_s, end_s) end))
end

local function blend_settings(montage, getter, property)
    local settings = try(function() return montage[getter](montage) end)
        or try(function() return montage[property] end)
    if not settings then return "null" end
    return object({
        time_s = scalar(try(function() return settings.BlendTime end)),
        option = scalar(try(function() return settings.BlendOption end)),
        custom_curve = scalar(name(try(function() return settings.CustomCurve end))),
    })
end

function observer.montage_settings(montage)
    local asset = name(montage)
    if not asset then return "null" end
    if montage_settings[asset] then return montage_settings[asset] end
    local settings = object({
        rate_scale = scalar(try(function() return montage.RateScale end)),
        blend_in = blend_settings(montage, "GetBlendInArgs", "BlendIn"),
        blend_out = blend_settings(montage, "GetBlendOutArgs", "BlendOut"),
        blend_mode_in = scalar(try(function() return montage.BlendModeIn end)),
        blend_mode_out = scalar(try(function() return montage.BlendModeOut end)),
        blend_out_trigger_time_s = scalar(try(function() return montage.BlendOutTriggerTime end)),
        auto_blend_out = scalar(try(function() return montage.bEnableAutoBlendOut end)),
        blend_profile_in = scalar(name(try(function() return montage.BlendProfileIn end))),
        blend_profile_out = scalar(name(try(function() return montage.BlendProfileOut end))),
        time_stretch_curve_name = scalar(try(function() return montage.TimeStretchCurveName:ToString() end)),
        time_stretch_marker_count = scalar(try(function() return montage.TimeStretchCurve.Markers:GetArrayNum() end)),
    })
    montage_settings[asset] = settings
    return settings
end

local function parameter_value(parameter)
    return try(function() return parameter:get() end)
end

local function describe_argument(value)
    local primitive = scalar(value)
    if primitive ~= "null" then return primitive end
    local path = weak_name(value)
    if path then return scalar(path) end
    local label = fname(value)
    if label then return scalar(label) end
    local x, y = field(value, "X"), field(value, "Y")
    if type(x) == "number" and type(y) == "number" then
        return object({x = scalar(x), y = scalar(y), z = scalar(field(value, "Z"))})
    end
    local nested = field(value, "Value")
    if type(field(nested, "X")) == "number" then
        return object({value = vector(function() return nested end), value_type = scalar(field(value, "ValueType"))})
    end
    local settings = field(value, "Blend") or value
    if type(field(settings, "BlendTime")) == "number" then
        return object({
            blend_time_s = scalar(field(settings, "BlendTime")),
            blend_option = scalar(field(settings, "BlendOption")),
            custom_curve = scalar(weak_name(field(settings, "CustomCurve"))),
            blend_mode = scalar(field(value, "BlendMode")),
            blend_profile = scalar(weak_name(field(value, "BlendProfile"))),
        })
    end
    return array(value, function(entry) return scalar(weak_name(entry) or entry) end)
end


observer.safe=try
observer.path=name
observer.scalar=scalar
observer.object=object
observer.vec=vector
observer.transform=transform
observer.field=field
observer.fname=fname
observer.array=array
observer.argument=describe_argument
observer.foot_state=post_process_foot_state
return observer
