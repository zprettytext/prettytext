#ifndef __ZWLINK_LIST_H
#define __ZWLINK_LIST_H

struct linklist_head {
	struct linklist_head *next;
};

#define LINKLIST_HEAD_INIT(name) { &(name)}

#define LINKLIST_HEAD(name) \
struct linklist_head name = LINKLIST_HEAD_INIT(name)

static inline void INIT_LINKLIST_HEAD(struct linklist_head *list)
{
	list->next = 0;
}


static inline void linklist_add(struct linklist_head *newl, struct linklist_head *head)
{
  head->next = newl;
  newl->next = nullptr;
}


static inline linklist_head * linklist_del(struct linklist_head *prev, struct linklist_head *node)
{
	prev->next = node->next;
  node->next = 0;

  return prev->next;
}


#define linklist_entry(ptr, type, member) \
	((type *)((char *)(ptr)-(unsigned long)(&((type *)0)->member)))


#define linklist_for_each(pos, head) \
	for (pos = head; pos != 0; \
	pos = pos->next)


#define linklist_for_each_safe(pos, n, head) \
	for (pos = head.next, n = pos->next; pos != 0; \
	pos = n, n = pos->next)


#define linklist_for_each_entry(ltype,pos, head, member)                \
	for (pos = linklist_entry((head)->next, ltype, member);    \
	&pos->member.next != 0;                     \
	pos = linklist_entry(pos->member.next, ltype, member))


#define linklist_for_each_entry_safe(ltype,pos, n, head, member)            \
	for (pos = linklist_entry((head)->next, ltype, member),    \
	n = linklist_entry(pos->member.next, ltype, member);    \
	&pos->member.next != 0;                   \
	pos = n, n = linklist_entry(n->member.next, ltype, member))



#endif
