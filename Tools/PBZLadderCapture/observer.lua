-- UE4SS game-thread observer. Loading this file arms the command listener only.
local base,mod=...
local R=assert(loadfile(mod.."/animation.lua"))()
local H=require("UEHelpers")
local safe,path,J,num,field=R.safe,R.path,R.object,R.scalar,R.field
local control=base.."/control/"
local token=tostring(os.time()).."-"..tostring({}):gsub("[^%w]","")
local state,last_id="armed",nil
local run,pc,pawn,mesh,anim,ability,volume
local bones,mesh_key,hooks,hook_errors,asset_seen={},nil,{},{},{}
local previous,older,motion_class=nil,nil,nil
local sequence,frames,poses=0,0,0
local last_frame,next_lookup=-1,0
local last_error
local function read(file)
    local f=io.open(file,"rb");if not f then return end
    local v=f:read("*l");f:close();return v
end
local function status()
    local f=assert(io.open(control.."status.json","wb"))
    f:write(J({session=num(token),state=num(state),id=num(run and run.id or last_id),
        heartbeat=num(os.time()),pawn=num(path(pawn)),mesh=num(path(mesh)),animation=num(path(anim)),
        frames=num(frames),events=num(sequence),error=num(last_error)}));f:close()
end
local function identity(x) return safe(function() return x:GetAddress() end) end
local function same(x,y)return path(x)~=nil and identity(x)==identity(y) end
local function finish(result,message)
    local current=run;run=nil
    if current then
        for _,file in pairs(current.files) do file:close() end
        local f=assert(io.open(current.folder.."/result.json","wb"))
        f:write(J({id=num(current.id),state=num(result),frames=num(frames),events=num(sequence),
            pose_frames=num(poses),error=num(message)}));f:close()
    end
    state=result;last_error=message;status()
end
local function write(stream,row)
    local f=run.files[stream];assert(f:write(row,"\n"))
end
local function header(kind,frame,t)
    return {id=num(run.id),game_frame=num(frame),game_time_s=num(t),sample_phase=num(kind),
        world=num(path(safe(function() return H:GetWorld() end))),pawn=num(path(pawn)),mesh=num(path(mesh)),anim_instance=num(path(anim))}
end
local function clock()
    local k=H:GetKismetSystemLibrary()
    return k:GetFrameCount(),safe(function() return k:GetGameTimeInSeconds(pawn) end)
end
local function resolve()
    pc=H:GetPlayerController()
    local newpawn=path(pc) and field(pc,"Pawn") or nil
    if not same(newpawn,pawn) then ability=nil;volume=nil;next_lookup=0 end
    pawn=newpawn;mesh=path(pawn) and field(pawn,"Mesh") or nil;anim=path(mesh) and safe(function() return mesh:GetAnimInstance() end) or nil
end
local function abi_owner(obj)return same(safe(function()return obj:GetAvatarActorFromActorInfo()end),pawn)end
local function actor_transform(a)return R.transform(safe(function()return a:GetTransform()end) or safe(function()return a:K2_GetActorTransform()end))end
local function component_transform(c)return R.transform(safe(function()return c:K2_GetComponentToWorld()end))end
local function scalar_field(o,k)return num(field(o,k))end
local function rotation(r)
    return r and J({pitch=num(field(r,"Pitch")),yaw=num(field(r,"Yaw")),roll=num(field(r,"Roll"))}) or "null"
end
local function component(c)
    if not path(c)then return "null" end
    return J({path=num(path(c)),world=component_transform(c),position_cm=R.vec(function()return c:K2_GetComponentLocation()end),
        rotation_deg=rotation(safe(function()return c:K2_GetComponentRotation()end)),half_extent_cm=R.vec(function()return c:GetScaledBoxExtent()end),
        sphere_radius_cm=num(safe(function()return c:GetScaledSphereRadius()end))})
end
local function ability_fields(frame)
    if not path(ability) and frame>=next_lookup then
        next_lookup=frame+30
        for _,cls in ipairs({"GA_SpecialMove_ClimLadder_C","GA_ASM_ClimLadder_2_C"}) do
            for _,a in ipairs(safe(function()return FindAllOf(cls)end) or {}) do if abi_owner(a) then ability=a;break end end
            if path(ability)then break end
        end
    end
    if path(ability)then
        local v=safe(function()return ability:GetCurrentSpecialMoveVolume()end)
        if path(v)then volume=v end
    end
    local locs={}
    for _,k in ipairs({"TopCollision","BottomCollision","TopBox","BottomBox","LadderBox","BottomTarget","TargetLocation"}) do
        locs[k]=component(field(volume,k))
    end
    return J({ability=num(path(ability)),active=num(safe(function()return ability:IsActive()end)),
        timeline=num(R.fname(field(ability,"CurrentTimelineName"))),timeline_object=num(path(field(ability,"CurrentTimeline"))),
        distance_to_end_property=scalar_field(ability,"DistanceToEnd"),volume=num(path(volume)),volume_world=actor_transform(volume),
        ladder_amount=scalar_field(volume,"LadderAmount"),broken=scalar_field(volume,"bBroken"),fold=scalar_field(volume,"bFold"),
        end_components=J(locs)})
end
local function lookup_bones()
    local key=tostring(identity(mesh))..":"..tostring(path(field(mesh,"SkeletalMeshAsset")) or path(safe(function()return mesh:GetSkinnedAsset()end)))
    if mesh_key==key and #bones>0 then return end
    mesh_key=key;bones={}
    local count=safe(function()return mesh:GetNumBones()end) or 0
    for i=0,count-1 do
        local k=mesh:GetBoneName(i)
        bones[#bones+1]={key=k,name=R.fname(k),parent=R.fname(safe(function()return mesh:GetParentBone(k)end))}
    end
    local list={}
    for i,b in ipairs(bones)do list[i]=J({index=num(i-1),name=num(b.name),parent=num(b.parent)})end
    write("assets",J({type=num("skeleton"),mesh_key=num(key),bones="["..table.concat(list,",").."]"}))
end
local function pose(frame,t)
    lookup_bones()
    local transforms={}
    for i,b in ipairs(bones)do
        transforms[i]=R.transform(safe(function()return mesh:GetBoneTransform(b.key,2)end))
    end
    local row=header("engine_tick_pre_cached_pose",frame,t)
    row.mesh_key=num(mesh_key);row.space=num("component");row.transforms="["..table.concat(transforms,",").."]"
    write("pose",J(row));poses=poses+1
end
local function cached_asset(m)
    local key=path(m);if not key or asset_seen[key]then return end
    local row={type=num("montage_definition"),asset=num(key),settings=R.montage_settings(m),
        slot_tracks=R.asset_slot_tracks(m),notifies=R.asset_notifies(m)}
    write("assets",J(row));asset_seen[key]=true
end
local function query(m)
    if not path(m)then return "null" end
    return J({asset=num(path(m)),position_s=num(safe(function()return anim:Montage_GetPosition(m)end)),
        section=num(R.fname(safe(function()return anim:Montage_GetCurrentSection(m)end))),
        play_rate=num(safe(function()return anim:Montage_GetPlayRate(m)end)),
        playing=num(safe(function()return anim:Montage_IsPlaying(m)end)),active=num(safe(function()return anim:Montage_IsActive(m)end))})
end
local function instance_list()
    return R.array(field(anim,"MontageInstances"),function(i)
        return J({asset=num(path(field(i,"Montage"))),instance_id=scalar_field(i,"InstanceID"),
            position_s=scalar_field(i,"Position"),rate=scalar_field(i,"PlayRate"),
            weight=scalar_field(field(i,"Blend"),"BlendedValue"),desired_weight=scalar_field(field(i,"Blend"),"DesiredValue")})
    end)
end
local function sample()
    if not run then return end
    resolve()
    local frame,t=clock()
    if frame==last_frame then return end
    local row=header("engine_tick_pre",frame,t)
    if path(anim)and type(t)=="number" then
        local m=safe(function()return anim:GetCurrentActiveMontage()end)
        local position=safe(function()if path(m)then return anim:Montage_GetPosition(m)end end)
        cached_asset(m)
        if previous and previous.anim==identity(anim) and previous.asset~=path(m) then older=previous.obj end
        if previous and previous.anim~=identity(anim)then older=nil end
        row.active_montage=query(m);row.previous_asset_public_query=query(older)
        row.reflected_instances=instance_list()
        row.instances_status=num(row.reflected_instances=="null" and "unavailable" or "reflected")
        row.asset_interval_root="null"
        if previous and path(m) and previous.frame==frame-1 and previous.anim==identity(anim) and previous.asset==path(m)
            and position and previous.position and position>previous.position and t>previous.t
            and previous.section==R.fname(safe(function()return anim:Montage_GetCurrentSection(m)end))
            and position-previous.position<=(t-previous.t)*math.max(1,math.abs(safe(function()return anim:Montage_GetPlayRate(m)end)or 1))*2+.01 then
            row.asset_interval_root=J({from_s=num(previous.position),to_s=num(position),delta=R.asset_root_delta(m,previous.position,position)})
        end
        previous={anim=identity(anim),obj=m,asset=path(m),position=position,t=t,frame=frame,section=R.fname(safe(function()return anim:Montage_GetCurrentSection(m)end))}
        local slots={}
        for _,slot in ipairs({"DefaultSlot","UpperBody","UpperBodyAimOverride"}) do
            slots[slot]=num(safe(function()return anim:Blueprint_GetSlotMontageLocalWeight(FName(slot))end))
        end
        row.slot_local_weights=J(slots)
        row.post_process=num(path(safe(function()return mesh:GetPostProcessInstance()end)))
        row.skeletal_mesh=num(path(safe(function()return mesh:GetSkinnedAsset()end)));row.mesh_visible=num(safe(function()return mesh:IsVisible()end))
        row.mesh_world=component_transform(mesh);row.capsule=component(field(pawn,"CapsuleComponent"));row.actor_world=actor_transform(pawn)
        row.velocity_cm_s=R.vec(function()return pawn:GetVelocity()end)
        local move=field(pawn,"CharacterMovement"); row.movement_mode=scalar_field(move,"MovementMode")
        row.move_input=R.vec(function()return pawn:GetLastMovementInputVector()end)
        local root=field(move,"RootMotionParams")
        row.movement_root=J({present=scalar_field(root,"bHasRootMotion"),blend=scalar_field(root,"BlendWeight"),
            transform=field(root,"bHasRootMotion")==true and R.transform(field(root,"RootMotionTransform")) or "null"})
        row.warp=R.warp_state(pawn);row.ladder=ability_fields(frame);row.ik_properties=R.foot_state(mesh,anim)
        local camera=field(pc,"PlayerCameraManager")
        row.camera=J({position_cm=R.vec(function()return camera:GetCameraLocation()end),
            rotation_deg=rotation(safe(function()return camera:GetCameraRotation()end)),fov_deg=num(safe(function()return camera:GetFOVAngle()end)),
            control_rotation_deg=rotation(safe(function()return pc:GetControlRotation()end))})
        local keys={}
        for _,k in ipairs({"SpaceBar","W","S","A","D","Gamepad_FaceButton_Bottom"})do
            keys[k]=num(safe(function()return pc:IsInputKeyDown({KeyName=FName(k)})end))
        end
        keys.Gamepad_LeftY=num(safe(function()return pc:GetInputAnalogKeyState({KeyName=FName("Gamepad_LeftY")})end))
        row.input_snapshot=J(keys)
        local curves={}
        for _,k in ipairs({"FootSelection","FootSteady_L","FootSteady_R","FootStep_L","FootStep_R","DisableLegIK"})do
            -- GetCurveValue can return zero on a missing curve. Save a value only on a successful presence query.
            local ok,v=safe(function() return anim:GetCurveValueWithDefault(FName(k),-999999) end)
            if type(ok)=="number" and ok~=-999999 then curves[k]=num(ok) elseif ok==true and type(v)=="number" then curves[k]=num(v) else curves[k]="null" end
        end
        row.curves=J(curves)
        local contacts={}
        for _,b in ipairs({"root","pelvis","hand_l","hand_r","foot_l","foot_r","ball_l","ball_r","interaction"})do
            local k=FName(b)
            local index=safe(function()return mesh:GetBoneIndex(k)end)
            contacts[b]=index and index>=0 and R.transform(safe(function()return mesh:GetSocketTransform(k,0)end))or "null"
        end
        row.bones_world=J(contacts)
        pose(frame,t)
    else
        row.availability=num("local_character_or_clock_unavailable");previous=nil;older=nil
    end
    write("frames",J(row));frames=frames+1;last_frame=frame
    if frames==1 or frames%15==0 then for _,f in pairs(run.files)do f:flush()end end
end
local function event(scope,symbol,phase,ctx,...)
    if not run then return end
    local a=ctx:get();local args={...}
    if scope=="volume" then
        local who=safe(function()return args[1]:get()end)
        if not same(who,pawn) and not same(who,pc) then return end
        volume=a
    elseif scope=="ability" then
        if not abi_owner(a) then return end;ability=a
    elseif scope=="pawn" then if not same(a,pawn)then return end
    elseif not same(a,anim)then return end
    local f,t=clock();local row=header(phase,f,t)
    sequence=sequence+1;row.event_sequence=num(sequence);row.symbol=num(symbol);row.object=num(path(a));row.scope=num(scope)
    local params={}
    for i=1,select("#",...) do params[i]=R.argument(safe(function()return args[i]:get()end)) end
    row.arguments="["..table.concat(params,",").."]"
    row.active_montage=query(safe(function()return anim:GetCurrentActiveMontage()end))
    write("events",J(row))
end
local function install_hooks()
    local function hook(base_name,list,scope,phase)
        for _,n in ipairs(list) do
            local sym=base_name..":"..n
            if not hooks[sym] and path(safe(function()return StaticFindObject(sym)end))then
                local ok,id=pcall(RegisterHook,sym,function(...)
                    if run then local good,err=pcall(event,scope,sym,phase,...);if not good then hook_errors[sym]=tostring(err)end end
                end)
                if ok and type(id)=="number" then hooks[sym]=true else hook_errors[sym]=tostring(id)end
            end
        end
    end
    hook("/Game/RenewalContent/Actors/SpecialMove/Volume/BP_SpecialMove_ClimLadder.BP_SpecialMove_ClimLadder_C",
        {"OnActorEnteredInteract","OnInteract","OnActorExitedInteract"},"volume","blueprint_post")
    for _,base_name in ipairs({"/AdvancedSpecialMove/GA/GA_SpecialMove_ClimLadder_Base.GA_SpecialMove_ClimLadder_Base_C",
        "/AdvancedSpecialMove/GA/GA_ASM_ClimLadderBase.GA_ASM_ClimLadderBase_C"})do
        hook(base_name,{"K2_ActivateAbility","K2_OnEndAbility","EndInteract"},"ability","blueprint_post")
    end
    for _,pair in ipairs({{pawn,{"OnLanded","K2_OnMovementModeChanged"},"pawn"},{anim,{"AnimNotify_AN_FootPlant_Left","AnimNotify_AN_FootPlant_Right"},"anim"}})do
        local class=path(safe(function()return pair[1]:GetClass()end))
        if class then hook(class:match("^%S+ (.+)$"),pair[2],pair[3],"blueprint_post")end
    end
    hook("/Script/Engine.AnimInstance",{"Montage_Play","Montage_PlayWithBlendIn","Montage_PlayWithBlendSettings","Montage_Stop",
        "Montage_StopWithBlendOut","Montage_StopWithBlendSettings","Montage_SetPosition","Montage_SetPlayRate","Montage_JumpToSection"},"montage_api","ufunction_pre")
end
local function hook_report()
    local h,e={},{}
    for k in pairs(hooks)do h[#h+1]=num(k)end;table.sort(h)
    for k,v in pairs(hook_errors)do e[k]=num(v)end
    return J({registered="["..table.concat(h,",").."]",errors=J(e)})
end
local function start(id)
    local folder=base.."/runs/"..id
    if read(folder.."/intent")~=token or read(folder.."/result.json") or read(folder.."/claimed") then return end
    local claim=assert(io.open(folder.."/claimed","wb"));claim:write(token);claim:close()
    run={id=id,folder=folder,files={}};last_id=id
    for _,k in ipairs({"frames","events","assets","pose"}) do run.files[k]=assert(io.open(folder.."/"..k..".jsonl","wb")) end
    asset_seen={};bones={};mesh_key=nil;previous=nil;older=nil;last_frame=-1;sequence=0;frames=0;poses=0
    state="active";last_error=nil;write("assets",J({type=num("hooks_at_start"),registration=hook_report()}));status()
end
local last_poll=0
local function poll()
    -- Boot and map loading use no reflected object access until the operator requests a pawn probe.
    if not run and read(control.."probe.request")~=token then status();return end
    resolve()
    if run then
        if read(control.."stop.request")==token.." "..run.id then
            write("assets",J({type=num("hooks_at_stop"),registration=hook_report()}));finish("finished",nil)
        end
    else
        if state~="finished" and state~="error" then state=path(anim) and "ready" or "waiting_for_pawn" end
        local cmd=read(control.."start.request")
        local sess,id
        if cmd then sess,id=cmd:match("^(%S+) ([%w%-]+)$") end
        if sess==token and id and id~=last_id and path(anim)then start(id)end
    end
    if path(anim) and os.time()-last_poll>=2 then install_hooks();last_poll=os.time()end
    status()
end
local function checked(fn)
    local ok,err=pcall(fn);if not ok then
        if run then finish("error",tostring(err))else last_error=tostring(err);status()end
    end
end
if EngineTickAvailable and type(LoopInGameThreadAfterFrames)=="function" then
    status()
    LoopInGameThreadWithDelay(250,function()checked(poll)end)
    LoopInGameThreadAfterFrames(1,function()if run then checked(sample)end end)
else state="error";last_error="UE4SS game-thread EngineTick unavailable";status()end


