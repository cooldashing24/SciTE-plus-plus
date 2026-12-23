-- note
BEGIN
  SELECT id, 'hi' AS label
  FROM items
  WHERE count = 42;
END;
