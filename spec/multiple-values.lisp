;;; Multiple values (CLHS 3.1.7, 5.2, 5.3). Start with a producer and
;;; a count, then put the result through one or more passages.
(define producer (seq (or values values-list) (or 0 1 2 3 20)))
;; INSIDE is the previous form. NOTE records a step in the evaluation.
;; Each passage has its own DESTINATION. A program with a refused passage is refused as a whole.
(define passage
  (or (list funcall (list function (list lambda (list) inside)))
      (list multiple-value-call (list function values) (list values) inside)
      (list multiple-value-prog1 inside note (list values 8 9))
      (list block destination (list let (list (list unused 0)) (list return-from destination inside)) 0)
      (refused (list unwind-protect inside note (list values 7 6)))
      (refused (list catch :end (list unwind-protect
                                      (list multiple-value-prog1 (list throw :end inside) note) note)))
      (refused (list block destination
                     (list flet (list (list leave (list) (list unwind-protect (list return-from destination inside) note)))
                           (list leave)) 0))))

;; Each alternative gives a kind and a form. NAMES are fresh variables,
;; BINDINGS initialize them, REPORT returns them, INDEX selects a value.
;; BEFORE and AFTER are two more producers, each with its own note.
(define consumer
  (or (list multiple-value-bind (list multiple-value-bind names inside (list values report 42)))
      (list multiple-value-setq
            (list let bindings (list list (list multiple-value-list (list multiple-value-setq names inside))
                                     report)))
      (list multiple-value-call (list multiple-value-call (list function list) before inside after))
      (list multiple-value-list (list multiple-value-list inside))
      (list nth-value (list nth-value index inside))
      (list primary (list values inside))))

(program multiple-values "3.1.7" required supported consumer)
