(events-subscribe "INIT" (fn (event path)
  (editor-message "vix lisp loaded")))

(plugin-autoload "lisp/plugins")
(plugin-autoload ".config/vix/plugins")

(def git (plugin-get "git"))
(if git (git) (editor-message "git plugin not found"))
