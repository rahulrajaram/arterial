;;; Packages (CLHS 11.1.1.2, 11.2). QA-A and QA-B export distinct
;;; symbols named PUBLIC. PRIVATE is internal to QA-A. Only QA-C
;;; uses the other packages. The order here need not be the order
;;; in which DEFPACKAGE processes its options.
(define providers
  (seq (list defpackage :qa-a (list :use :cl) (list :nicknames :qa-n)
             (list :intern private) (list :export public))
       (list defpackage :qa-b (list :use :cl) (list :export public))))
(define provider (or :qa-a :qa-n))
(define client
  (or (list inherit (list :use :cl provider))
      (list re-export (list :export public) (list :use :cl provider))
      (list import (list :use :cl) (list :import-from provider public private))
      (list shadow (list :use :cl provider :qa-b) (list :shadow public))
      (list shadowing-import (list :use :cl provider :qa-b)
            (list :shadowing-import-from (or provider :qa-b) public))
      (list conflict (list :use :cl provider :qa-b))))

;; Each lookup reports the name, identity, home and status. FRESH-NAME
;; has not appeared as a token when the first lookup runs (2.3.5).
(define lookups
  (seq (list find-symbol fresh-name) (list intern fresh-name)
       (list intern fresh-name :qa-c) (list find-symbol fresh-name :qa-c)
       (list find-symbol public) (list intern public)
       (list find-symbol private) (list find-symbol private provider)))
(define new-symbols
  (list let (list (list x (list gensym)) (list y (list gensym)))
        (list list (list eq x y) (list symbol-package x) (list symbol-package y))))

;; A single colon requires an external symbol. Two colons can create
;; one, even in a form that calls FIND-SYMBOL before it quotes the token.
(define observations
  (seq (list list (list eq local-token a-token) (list eq local-token b-token)
             (list eq a-token b-token) (list eq a-token alias-token)
             (list eq local-token client-token)
             (list eq fresh-token (list find-symbol fresh-name)))
       (list multiple-value-bind (list s status) (list find-symbol fresh-name :qa-a)
             (list list status (list eq s created-token) (list eq s fresh-token)))))
(define report-lookup
  (list multiple-value-bind (list s status) lookup
        (list list (list symbol-name s) status (list eq s a-token) (list eq s hidden-token)
              (list eq (list symbol-package s) (list find-package :qa-c))
              (list eq (list symbol-package s) (list symbol-package a-token)))))

;; The same without the functions that look symbols up.
(define identities
  (list list (list eq local-token a-token) (list eq local-token b-token)
        (list eq a-token b-token) (list eq a-token alias-token)
        (list eq local-token client-token)
        (list eq (list symbol-package local-token) (list symbol-package a-token))
        (list package-name (list symbol-package local-token))))

;; Only PRINT-NAMES tests printed prefixes (22.1.3.3.1).
(program packages "11.2" required supported
  (or client client client
      (list print-names (list :use :cl (? provider)))
      (list not-external (list :use :cl))))
(program symbol-lookups "11.2" required supported
  (or client client client
      (list gensym (list :use :cl))))
