-- ===========================================================
-- Title		:	usp_RetrieveSaleList
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-20
-- Description	:	³» ÆÇ¸Å Á¤º¸¸¦ Á¶È¸
-- ===========================================================
CREATE PROCEDURE dbo.usp_RetrieveSaleList
(
	@SellerPCID		BIGINT,
	@SearchCount	INT,
	@SearchType		TINYINT,
	@OrderType		TINYINT,
	@SearchKey		BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SellerPCID, -1) <= 0
				OR	ISNULL(@SearchCount, -1) <= 0
				OR	ISNULL(@SearchType, 0) NOT IN (1, 2, 3)
				OR	ISNULL(@OrderType, 0) NOT IN (1, 2)
				OR	(@SearchType IN (2, 3) AND ISNULL(@SearchKey, -1) <= 0)	)
			RAISERROR(N'invalid parameter, sellerPcId:0x%I64X, searchCount:%d, searchType:%d, orderType:%d, searchKey:0x%I64X', 16, @ERR_FAILURE,
											@SellerPCID, @SearchCount, @SearchType, @OrderType, @SearchKey);
		
		BEGIN
			IF	(@SearchType = 1)	BEGIN
				IF	(@OrderType = 1)	BEGIN
					-- First, Asc
					SELECT	Sale.SaleID,
							Sale.SaleType,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.TopBidPrice,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.[Level],
							Item.[Exp],
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleID,
										SaleType,
										SalePrice,
										UnitPrice,
										TopBidPrice,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
								WHERE	SaleStatus	= 2	-- ÆÇ¸Å Áß
								AND		SellerPCID	= @SellerPCID
								ORDER BY SaleStatus ASC, SellerPCID ASC, SaleID ASC
							)	Sale
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										[Level],
										[Exp],
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= Sale.SaleID
					ORDER BY SaleID ASC;
				END
				ELSE IF	(@OrderType = 2)	BEGIN
					-- First, Desc
					SELECT	Sale.SaleID,
							Sale.SaleType,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.TopBidPrice,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.[Level],
							Item.[Exp],
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleID,
										SaleType,
										SalePrice,
										UnitPrice,
										TopBidPrice,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
								WHERE	SaleStatus	= 2	-- ÆÇ¸Å Áß
								AND		SellerPCID	= @SellerPCID
								ORDER BY SaleStatus DESC, SellerPCID DESC, SaleID DESC
							)	Sale
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										[Level],
										[Exp],
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= Sale.SaleID
					ORDER BY SaleID DESC;
				END
			END
			ELSE IF (@SearchType = 2)	BEGIN
				IF	(@OrderType = 1)	BEGIN
					-- Next, Asc
					SELECT	Sale.SaleID,
							Sale.SaleType,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.TopBidPrice,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.[Level],
							Item.[Exp],
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleID,
										SaleType,
										SalePrice,
										UnitPrice,
										TopBidPrice,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
								WHERE	SaleStatus	= 2	-- ÆÇ¸Å Áß
								AND		SellerPCID	= @SellerPCID
								AND		SaleID		> @SearchKey
								ORDER BY SaleStatus ASC, SellerPCID ASC, SaleID ASC
							)	Sale
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										[Level],
										[Exp],
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= Sale.SaleID
					ORDER BY SaleID ASC;
				END
				ELSE IF	(@OrderType = 2)	BEGIN
					-- Next, Desc
					SELECT	Sale.SaleID,
							Sale.SaleType,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.TopBidPrice,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.[Level],
							Item.[Exp],
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleID,
										SaleType,
										SalePrice,
										UnitPrice,
										TopBidPrice,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
								WHERE	SaleStatus	= 2	-- ÆÇ¸Å Áß
								AND		SellerPCID	= @SellerPCID
								AND		SaleID		< @SearchKey
								ORDER BY SaleStatus DESC, SellerPCID DESC, SaleID DESC
							)	Sale
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										[Level],
										[Exp],
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= Sale.SaleID
					ORDER BY SaleID DESC;
				END
			END
			ELSE IF (@SearchType = 3)	BEGIN
				IF	(@OrderType = 1)	BEGIN
					-- Prev, Asc
					SELECT	Sale.SaleID,
							Sale.SaleType,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.TopBidPrice,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.[Level],
							Item.[Exp],
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleID,
										SaleType,
										SalePrice,
										UnitPrice,
										TopBidPrice,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
								WHERE	SaleStatus	= 2	-- ÆÇ¸Å Áß
								AND		SellerPCID	= @SellerPCID
								AND		SaleID		< @SearchKey
								ORDER BY SaleStatus DESC, SellerPCID DESC, SaleID DESC
							)	Sale
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										[Level],
										[Exp],
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= Sale.SaleID
					ORDER BY SaleID DESC;
				END
				ELSE IF (@OrderType = 2)	BEGIN
					-- Prev, Desc
					SELECT	Sale.SaleID,
							Sale.SaleType,
							Sale.SalePrice,
							Sale.UnitPrice,
							Sale.TopBidPrice,
							Sale.SaleExpirationTime,
							Item.ItemType,
							Item.DataID,
							Item.[Level],
							Item.[Exp],
							Item.Amount,
							Item.ItemXmlData
					FROM	(
								SELECT	TOP(@SearchCount)
										SaleID,
										SaleType,
										SalePrice,
										UnitPrice,
										TopBidPrice,
										SaleExpirationTime
								FROM	dbo.Sale
								WITH	(READUNCOMMITTED, INDEX(IX_Sale_SaleStatus_SellerPCID_SaleID))
								WHERE	SaleStatus	= 2	-- ÆÇ¸Å Áß
								AND		SellerPCID	= @SellerPCID
								AND		SaleID		> @SearchKey
								ORDER BY SaleStatus ASC, SellerPCID ASC, SaleID ASC
							)	Sale
							INNER LOOP JOIN
							(
								SELECT	SaleID,
										ItemType,
										DataID,
										[Level],
										[Exp],
										Amount,
										CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
								FROM	dbo.SaleItem
								WITH	(READUNCOMMITTED)
							)	Item
							ON	Item.SaleID	= Sale.SaleID
					ORDER BY SaleID ASC;
				END
			END
		END
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
