// Waves the right hand while the avatar's own "wave" param is up (avatar.json "params"). A program sets it
// through Spatia's local API, e.g. a stream deck button:
//   curl -H "Authorization: Bearer $T" -d '{"name":"wave","value":1}' $U/avatar/param
// Everyone sees it: params travel with the avatar's menu.
function update() {
    var w = avatar.param("wave");
    if (w > 0) avatar.turn("hand.R", 0, 0, 1, w * Math.sin(avatar.time * 9) * 35);
}
