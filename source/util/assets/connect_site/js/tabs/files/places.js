// Quick-access places of the Files tab: the sidebar on desktop, the "Places" sheet on phones.
// Data only. To add a place, add a line: label is an i18n key ("files.…") or a plain name, icon a name from
// kinds.js fi() or ui/icons.js. A place under a writable drive is hidden while its folder is not on the console;
// places on the read-only system drive are always listed, with a lock. A place with ext opens as a gallery: every file
// with one of those extensions under it, newest first, instead of the folders the console sorts them into.
const hen = (name) => '/data/AniketosHEN/' + name;

export const PLACES = [
  { title: 'files.places.quick', items: [
    { label: '/data', path: '/data', icon: 'disk' },
    { label: 'files.place.pkg', path: '/data/pkg', icon: 'package' },
    { label: 'Homebrew', path: '/data/homebrew', icon: 'pad' },
    { label: 'files.place.screenshots', path: '/user/av_contents/photo', icon: 'image', ext: 'png,jpg,jpeg,jxr' },
    { label: 'files.place.clips', path: '/user/av_contents/video', icon: 'film', ext: 'mp4,webm' },
  ] },
  { title: 'AniketosHEN', items: [
    { label: 'AniketosHEN', path: '/data/AniketosHEN', icon: 'house' },
    { label: 'files.place.payloads', path: hen('payloads'), icon: 'play' },
    { label: 'files.place.plugins', path: hen('plugins'), icon: 'plug' },
    { label: 'files.place.pluginloader', path: hen('pluginloader'), icon: 'layers' },
    { label: 'SPRX', path: hen('sprx'), icon: 'chip' },
    { label: 'files.place.cheats', path: hen('cheats'), icon: 'wand' },
    { label: 'files.place.saves', path: hen('saves'), icon: 'save' },
    { label: 'files.place.dumps', path: hen('dumps'), icon: 'clouddl' },
    { label: 'ShellUI', path: hen('ShellUI'), icon: 'appwindow' },
    { label: 'files.place.update', path: hen('update'), icon: 'restart' },
  ] },
  // what the Home screen is dressed with: the folders the Console tab and the Shell Menu upload into
  { title: 'files.places.look', items: [
    { label: 'files.place.videos', path: hen('ShellUI/videos'), icon: 'film' },
    { label: 'files.place.backgrounds', path: hen('ShellUI/background'), icon: 'wallpaper' },
    { label: 'files.place.particles', path: hen('ShellUI/particles'), icon: 'sparkles' },
    { label: 'files.place.avatars', path: hen('ShellUI/avatars'), icon: 'user' },
    { label: 'files.place.icons', path: hen('ShellUI/icons'), icon: 'grid' },
    { label: 'files.place.fonts', path: hen('fonts'), icon: 'brush' },
  ] },
  { title: 'files.places.console', items: [
    { label: 'files.place.games', path: '/user/app', icon: 'disc' },
    { label: 'files.place.patches', path: '/user/patch', icon: 'download' },
    { label: 'files.place.users', path: '/user/home', icon: 'user' },
    { label: 'files.place.appmeta', path: '/user/appmeta', icon: 'grid' },
    { label: 'app.db', path: '/system_data/priv/mms', icon: 'box' },
  ] },
  { title: 'files.places.tools', items: [
    { label: 'etaHEN', path: '/data/etaHEN', icon: 'chip' },
    { label: 'ShadowMount', path: '/data/shadowmount', icon: 'layers' },
    { label: 'Itemzflow', path: '/data/itemzflow', icon: 'appwindow' },
    { label: 'Garlic', path: '/data/garlic', icon: 'package' },
    { label: 'CheatRunner', path: '/data/cheatrunner', icon: 'wand' },
    { label: 'Payload Manager', path: '/data/pldmgr', icon: 'play' },
    { label: 'ELF Arsenal', path: '/data/elf-arsenal', icon: 'file' },
  ] },
];
